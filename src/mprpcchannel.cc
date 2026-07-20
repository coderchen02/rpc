#include "mprpcchannel.h"
#include <string>
#include "rpcheader.pb.h"
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <unistd.h>
#include <errno.h>
#include "healthtracker.h"
#include "loadbalancer.h"
#include "mprpcapplication.h"
#include "mprpccontroller.h"
#include "rpcclientpolicy.h"
#include "servicecenter.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <set>
#include <sstream>
#include <vector>

namespace
{
void SetControllerFailed(google::protobuf::RpcController* controller, const std::string &errmsg)
{
    if (controller != nullptr)
    {
        controller->SetFailed(errmsg);
    }
}

std::string GenerateRequestId()
{
    static std::atomic<uint64_t> sequence{0};
    int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    std::ostringstream os;
    os << now_ms << "-" << getpid() << "-" << ++sequence;
    return os.str();
}

std::string EndpointKey(const RpcEndpoint &endpoint)
{
    return endpoint.ip + ":" + std::to_string(endpoint.port);
}

std::vector<RpcEndpoint> RemoveTriedEndpoints(const std::vector<RpcEndpoint> &endpoints,
                                              const std::set<std::string> &tried_endpoints)
{
    std::vector<RpcEndpoint> result;
    for (const auto &endpoint : endpoints)
    {
        if (tried_endpoints.find(EndpointKey(endpoint)) == tried_endpoints.end())
        {
            result.push_back(endpoint);
        }
    }
    return result;
}

bool WaitReadable(int fd, int timeout_ms)
{
    fd_set readfds;
    FD_ZERO(&readfds);
    FD_SET(fd, &readfds);

    struct timeval timeout;
    timeout.tv_sec = timeout_ms / 1000;
    timeout.tv_usec = (timeout_ms % 1000) * 1000;

    int ret = select(fd + 1, &readfds, nullptr, nullptr, &timeout);
    return ret > 0 && FD_ISSET(fd, &readfds);
}
}

/*
header_size + service_name method_name args_size + args
*/
// 所有通过stub代理对象调用的rpc方法，都走到这里了，统一做rpc方法调用的数据数据序列化和网络发送 
void MprpcChannel::CallMethod(const google::protobuf::MethodDescriptor* method,
                                google::protobuf::RpcController* controller, 
                                const google::protobuf::Message* request,
                                google::protobuf::Message* response,
                                google::protobuf:: Closure* done)
{
    const google::protobuf::ServiceDescriptor* sd = method->service();
    std::string service_name = sd->name(); // service_name
    std::string method_name = method->name(); // method_name

    // 获取参数的序列化字符串长度 args_size
    uint32_t args_size = 0;
    std::string args_str;
    if (request->SerializeToString(&args_str))
    {
        args_size = args_str.size();
    }
    else
    {
        SetControllerFailed(controller, "serialize request error!");
        return;
    }
    
    // 定义rpc的请求header
    mprpc::RpcHeader rpcHeader;
    rpcHeader.set_service_name(service_name);
    rpcHeader.set_method_name(method_name);
    rpcHeader.set_args_size(args_size);
    std::string request_id = GenerateRequestId();
    rpcHeader.set_request_id(request_id);

    uint32_t header_size = 0;
    std::string rpc_header_str;
    if (rpcHeader.SerializeToString(&rpc_header_str))
    {
        header_size = rpc_header_str.size();
    }
    else
    {
        SetControllerFailed(controller, "serialize rpc header error!");
        return;
    }

    // 组织待发送的rpc请求的字符串
    std::string send_rpc_str;
    send_rpc_str.insert(0, std::string((char*)&header_size, 4)); // header_size
    send_rpc_str += rpc_header_str; // rpcheader
    send_rpc_str += args_str; // args

    // 打印调试信息
    std::cout << "============================================" << std::endl;
    std::cout << "header_size: " << header_size << std::endl; 
    std::cout << "rpc_header_str: " << rpc_header_str << std::endl; 
    std::cout << "service_name: " << service_name << std::endl; 
    std::cout << "method_name: " << method_name << std::endl; 
    std::cout << "request_id: " << request_id << std::endl;
    std::cout << "args_str: " << args_str << std::endl; 
    std::cout << "============================================" << std::endl;

    RpcClientPolicy &policy = RpcClientPolicy::GetInstance();
    int max_attempts = policy.MaxAttempts(service_name, method_name);
    std::set<std::string> tried_endpoints;
    std::string last_error;
    std::string service_key = service_name + "/" + method_name;

    for (int attempt = 1; attempt <= max_attempts; ++attempt)
    {
    // 从客户端本地缓存获取实例列表；缓存未命中时ServiceCenter会同步拉取ZK并注册watcher。
    std::vector<RpcEndpoint> endpoints;
    std::string endpoint_error;
    if (!ServiceCenter::GetInstance().GetEndpoints(service_name, method_name, &endpoints, &endpoint_error))
    {
        SetControllerFailed(controller, endpoint_error);
        return;
    }

    // 过滤客户端本地已摘除的故障节点；如果全部被摘除，则回退到原始列表继续尝试。
    std::vector<RpcEndpoint> available_endpoints = HealthTracker::GetInstance().FilterAvailable(service_key, endpoints);
    if (available_endpoints.empty())
    {
        std::cout << "all providers are ejected, fallback to all endpoints. service_key:"
                  << service_key << std::endl;
        available_endpoints = endpoints;
    }

    available_endpoints = RemoveTriedEndpoints(available_endpoints, tried_endpoints);
    if (available_endpoints.empty())
    {
        last_error = service_key + " has no untried provider!";
        break;
    }

    // 负载均衡器只负责从实例快照里选择一个目标节点。
    RpcEndpoint selected_endpoint;
    std::string load_balance_error;
    if (!LoadBalancerManager::GetInstance().Select(service_key, available_endpoints, &selected_endpoint, &load_balance_error))
    {
        SetControllerFailed(controller, load_balance_error);
        return;
    }

    std::string ip = selected_endpoint.ip;
    uint16_t port = selected_endpoint.port;
    tried_endpoints.insert(EndpointKey(selected_endpoint));

    // 使用tcp编程，完成rpc方法的远程调用
    int clientfd = socket(AF_INET, SOCK_STREAM, 0);
    if (-1 == clientfd)
    {
        char errtxt[512] = {0};
        sprintf(errtxt, "create socket error! errno:%d", errno);
        HealthTracker::GetInstance().ReportFailure(service_key, selected_endpoint);
        last_error = errtxt;
        continue;
    }

    struct sockaddr_in server_addr;
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    server_addr.sin_addr.s_addr = inet_addr(ip.c_str());

    // 连接rpc服务节点
    if (-1 == connect(clientfd, (struct sockaddr*)&server_addr, sizeof(server_addr)))
    {
        close(clientfd);
        char errtxt[512] = {0};
        sprintf(errtxt, "connect error! errno:%d", errno);
        HealthTracker::GetInstance().ReportFailure(service_key, selected_endpoint);
        last_error = errtxt;
        continue;
    }

    // 发送rpc请求
    if (-1 == send(clientfd, send_rpc_str.c_str(), send_rpc_str.size(), 0))
    {
        close(clientfd);
        char errtxt[512] = {0};
        sprintf(errtxt, "send error! errno:%d", errno);
        HealthTracker::GetInstance().ReportFailure(service_key, selected_endpoint);
        last_error = errtxt;
        continue;
    }

    // 连接建立并发送请求后，最多等待指定时间；超时后幂等方法可换节点重试。
    if (!WaitReadable(clientfd, policy.RecvTimeoutMs()))
    {
        close(clientfd);
        char errtxt[512] = {0};
        sprintf(errtxt, "recv timeout! request_id:%s timeout_ms:%d", request_id.c_str(), policy.RecvTimeoutMs());
        HealthTracker::GetInstance().ReportFailure(service_key, selected_endpoint);
        last_error = errtxt;
        continue;
    }

    // 接收rpc请求的响应值
    char recv_buf[1024] = {0};
    int recv_size = 0;
    if (-1 == (recv_size = recv(clientfd, recv_buf, 1024, 0)))
    {
        close(clientfd);
        char errtxt[512] = {0};
        sprintf(errtxt, "recv error! errno:%d", errno);
        HealthTracker::GetInstance().ReportFailure(service_key, selected_endpoint);
        last_error = errtxt;
        continue;
    }

    // 反序列化rpc调用的响应数据
    // std::string response_str(recv_buf, 0, recv_size); // bug出现问题，recv_buf中遇到\0后面的数据就存不下来了，导致反序列化失败
    // if (!response->ParseFromString(response_str))
    if (!response->ParseFromArray(recv_buf, recv_size))
    {
        close(clientfd);
        char errtxt[512] = {0};
        sprintf(errtxt, "parse error! response_str:%s", recv_buf);
        HealthTracker::GetInstance().ReportFailure(service_key, selected_endpoint);
        last_error = errtxt;
        continue;
    }

    HealthTracker::GetInstance().ReportSuccess(service_key, selected_endpoint);
    close(clientfd);
    return;
    }

    if (last_error.empty())
    {
        last_error = service_key + " rpc call failed!";
    }
    SetControllerFailed(controller, last_error);
}
