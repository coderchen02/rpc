#include "rpcprovider.h"
#include "mprpcapplication.h"
#include "rpcheader.pb.h"
#include "logger.h"
#include "zookeeperutil.h"
#include <ctime>
#include <cstring>
#include <sstream>
#include <unistd.h>

/*
service_name =>  service描述   
                        =》 service* 记录服务对象
                        method_name  =>  method方法对象
json   protobuf
*/
// 这里是框架提供给外部使用的，可以发布rpc方法的函数接口
void RpcProvider::NotifyService(google::protobuf::Service *service)
{
    ServiceInfo service_info;

    // 获取了服务对象的描述信息
    const google::protobuf::ServiceDescriptor *pserviceDesc = service->GetDescriptor();
    // 获取服务的名字 如 UserServiceRpc
    std::string service_name = pserviceDesc->name();
    // 获取服务对象service的方法的数量 如 Login、Register
    int methodCnt = pserviceDesc->method_count();

    // std::cout << "service_name:" << service_name << std::endl;
    LOG_INFO("service_name:%s", service_name.c_str());
    // 遍历所有方法，存进 methodMap中
    for (int i=0; i < methodCnt; ++i)
    {
        // 获取了服务对象指定下标的服务方法的描述（抽象描述） UserService   Login
        const google::protobuf::MethodDescriptor* pmethodDesc = pserviceDesc->method(i);
        std::string method_name = pmethodDesc->name();
        // 方法名 → 方法描述
        service_info.m_methodMap.insert({method_name, pmethodDesc});

        LOG_INFO("method_name:%s", method_name.c_str());
    }
    // 保存服务对象
    service_info.m_service = service;
    // 存入服务注册表
    m_serviceMap.insert({service_name, service_info});
    /*  最终内存结构
    m_serviceMap
    {
    "UserServiceRpc" : {
        m_service : UserService 对象
        m_methodMap : {
            "Login"  : Login 方法描述
            "Register" : Register 方法描述
        }
    }
    }
    */
}

// 启动rpc服务节点，开始提供rpc远程网络调用服务
void RpcProvider::Run()
{
    // 读取配置文件rpcserver的信息 rpcserverip 和 rpcserverport
    std::string ip = MprpcApplication::GetInstance().GetConfig().Load("rpcserverip");
    uint16_t port = atoi(MprpcApplication::GetInstance().GetConfig().Load("rpcserverport").c_str());
    muduo::net::InetAddress address(ip, port);

    // 创建TcpServer对象
    muduo::net::TcpServer server(&m_eventLoop, address, "RpcProvider");

    // 绑定连接回调和消息读写回调方法  分离了网络代码和业务代码
    server.setConnectionCallback(std::bind(&RpcProvider::OnConnection, this, std::placeholders::_1));
    server.setMessageCallback(std::bind(&RpcProvider::OnMessage, this, std::placeholders::_1, 
            std::placeholders::_2, std::placeholders::_3));

    // 设置muduo库的线程数量
    server.setThreadNum(4);

    // 把当前rpc节点上要发布的服务全部注册到zk上面，让rpc client可以从zk上发现服务
    // session timeout   30s     zkclient 网络I/O线程  1/3 * timeout 时间发送ping消息
    ZkClient zkCli;
    zkCli.Start();
    std::string weight = MprpcApplication::GetInstance().GetConfig().Load("rpcserverweight");
    if (weight.empty())
    {
        weight = "100";
    }
    std::string env = MprpcApplication::GetInstance().GetConfig().Load("rpcserverenv");
    if (env.empty())
    {
        env = "default";
    }
    std::string version = MprpcApplication::GetInstance().GetConfig().Load("rpcserverversion");
    if (version.empty())
    {
        version = "v1";
    }
    std::string group = MprpcApplication::GetInstance().GetConfig().Load("rpcservergroup");
    if (group.empty())
    {
        group = "default";
    }
    std::string region = MprpcApplication::GetInstance().GetConfig().Load("rpcserverregion");
    if (region.empty())
    {
        region = "default";
    }
    std::string zone = MprpcApplication::GetInstance().GetConfig().Load("rpcserverzone");
    if (zone.empty())
    {
        zone = "default";
    }

    time_t start_time = time(nullptr);

    // 注册模型：
    // /Service/Method/providers 为永久路径
    // /Service/Method/providers/instance-xxx 为临时顺序节点，节点数据保存当前实例的完整元信息
    for (auto &sp : m_serviceMap) 
    {
        // /service_name   /UserServiceRpc
        std::string service_path = "/" + sp.first;
        zkCli.Create(service_path.c_str(), nullptr, 0);
        for (auto &mp : sp.second.m_methodMap)
        {
            // /service_name/method_name/providers   /UserServiceRpc/Login/providers
            std::string method_path = service_path + "/" + mp.first;
            std::string providers_path = method_path + "/providers";
            zkCli.CreateRecursive(providers_path);

            std::ostringstream instance_data;
            instance_data << "ip=" << ip
                          << ";port=" << port
                          << ";weight=" << weight
                          << ";status=ready"
                          << ";service=" << sp.first
                          << ";method=" << mp.first
                          << ";protocol=mprpc"
                          << ";version=" << version
                          << ";env=" << env
                          << ";group=" << group
                          << ";region=" << region
                          << ";zone=" << zone
                          << ";start_time=" << start_time
                          << ";pid=" << getpid();

            // 使用临时顺序节点避免同一方法多个provider实例互相覆盖；
            // provider进程退出或ZooKeeper会话失效后，该实例节点会自动删除。
            std::string instance_path = providers_path + "/instance-";
            std::string data = instance_data.str();
            zkCli.Create(instance_path.c_str(), data.c_str(), data.size(), ZOO_EPHEMERAL | ZOO_SEQUENCE);
        }
    }

    // rpc服务端准备启动，打印信息
    std::cout << "RpcProvider start service at ip:" << ip << " port:" << port << std::endl;

    // 启动网络服务
    server.start();
    m_eventLoop.loop(); 
}

// 新的socket连接回调
void RpcProvider::OnConnection(const muduo::net::TcpConnectionPtr &conn)
{
    if (!conn->connected())
    {
        // 和rpc client的连接断开了
        conn->shutdown();
    }
}

/*
在框架内部，RpcProvider和RpcConsumer协商好之间通信用的protobuf数据类型
service_name method_name args    定义proto的message类型，进行数据头的序列化和反序列化
                                 service_name method_name args_size
16UserServiceLoginzhang san123456   

header_size(4个字节) + header_str + args_str
10 "10"
10000 "1000000"
std::string   insert和copy方法 
*/
// 已建立连接用户的读写事件回调 如果远程有一个rpc服务的调用请求，那么OnMessage方法就会响应
void RpcProvider::OnMessage(const muduo::net::TcpConnectionPtr &conn, 
                            muduo::net::Buffer *buffer, 
                            muduo::Timestamp)
{
    // 网络上接收的远程rpc调用请求的字符流    Login args
    // 1. 把接收的数据全部读出来
    std::string recv_buf = buffer->retrieveAllAsString();

    // 从字符流中读取前4个字节的内容
    // 2. 前 4 字节是 header_size（协议头长度）
    uint32_t header_size = 0;
    recv_buf.copy((char*)&header_size, 4, 0);

    // 根据header_size读取数据头的原始字符流，反序列化数据，得到rpc请求的详细信息
    // 3. 截取协议头字符串
    std::string rpc_header_str = recv_buf.substr(4, header_size);

    // 4. 反序列化 protobuf 协议头
    mprpc::RpcHeader rpcHeader;
    std::string service_name;
    std::string method_name;
    std::string request_id;
    uint32_t args_size;
    if (rpcHeader.ParseFromString(rpc_header_str))
    {
        // 数据头反序列化成功
        service_name = rpcHeader.service_name();
        method_name = rpcHeader.method_name();
        request_id = rpcHeader.request_id();
        args_size = rpcHeader.args_size();
    }
    else
    {
        // 数据头反序列化失败
        std::cout << "rpc_header_str:" << rpc_header_str << " parse error!" << std::endl;
        return;
    }

    // 获取rpc方法参数的字符流数据
    // 5. 截取参数
    std::string args_str = recv_buf.substr(4 + header_size, args_size);

    // 打印调试信息
    std::cout << "============================================" << std::endl;
    std::cout << "header_size: " << header_size << std::endl; 
    std::cout << "rpc_header_str: " << rpc_header_str << std::endl; 
    std::cout << "service_name: " << service_name << std::endl; 
    std::cout << "method_name: " << method_name << std::endl; 
    std::cout << "request_id: " << request_id << std::endl;
    std::cout << "args_str: " << args_str << std::endl; 
    std::cout << "============================================" << std::endl;

    std::string request_cache_key;
    if (!request_id.empty())
    {
        request_cache_key = service_name + "/" + method_name + "/" + request_id;
        std::lock_guard<std::mutex> lock(m_requestCacheMutex);
        auto cache_it = m_requestCache.find(request_cache_key);
        if (cache_it != m_requestCache.end())
        {
            // 同一个provider内已完成的重复请求，不再执行业务方法，直接返回上次响应。
            conn->send(cache_it->second);
            conn->shutdown();
            return;
        }
    }

    // 获取service对象和method对象
    // 6. 找服务
    auto it = m_serviceMap.find(service_name);
    if (it == m_serviceMap.end())
    {
        std::cout << service_name << " is not exist!" << std::endl;
        return;
    }
    // 7. 找方法
    auto mit = it->second.m_methodMap.find(method_name);
    if (mit == it->second.m_methodMap.end())
    {
        std::cout << service_name << ":" << method_name << " is not exist!" << std::endl;
        return;
    }
    // 8. 拿到服务对象和方法对象
    google::protobuf::Service *service = it->second.m_service; // 获取service对象  new UserService
    const google::protobuf::MethodDescriptor *method = mit->second; // 获取method对象  Login

    // 生成rpc方法调用的请求request和响应response参数
    // 9. 生成 request 对象，并反序列化参数
    google::protobuf::Message *request = service->GetRequestPrototype(method).New();
    if (!request->ParseFromString(args_str))
    {
        std::cout << "request parse error, content:" << args_str << std::endl;
        return;
    }
    // 10. 生成 response 对象
    google::protobuf::Message *response = service->GetResponsePrototype(method).New();
    // 11. 绑定回调：执行完方法后发送响应
    // 给下面的method方法的调用，绑定一个Closure的回调函数
    google::protobuf::Closure *done = google::protobuf::NewCallback<RpcProvider, 
                                                                    const muduo::net::TcpConnectionPtr&, 
                                                                    google::protobuf::Message*,
                                                                    std::string>
                                                                    (this, 
                                                                    &RpcProvider::SendRpcResponse, 
                                                                    conn, response, request_cache_key);

    // 在框架上根据远端rpc请求，调用当前rpc节点上发布的方法
    // new UserService().Login(controller, request, response, done)
     // 12. 真正调用业务方法
    service->CallMethod(method, nullptr, request, response, done);
}

// Closure的回调操作，用于序列化rpc的响应和网络发送
void RpcProvider::SendRpcResponse(const muduo::net::TcpConnectionPtr& conn, 
                                  google::protobuf::Message *response,
                                  std::string request_cache_key)
{
    std::string response_str;
    if (response->SerializeToString(&response_str)) // response进行序列化
    {
        if (!request_cache_key.empty())
        {
            std::lock_guard<std::mutex> lock(m_requestCacheMutex);
            m_requestCache[request_cache_key] = response_str;
        }
        // 序列化成功后，通过网络把rpc方法执行的结果发送会rpc的调用方
        conn->send(response_str);
    }
    else
    {
        std::cout << "serialize response_str error!" << std::endl; 
    }
    conn->shutdown(); // 模拟http的短链接服务，由rpcprovider主动断开连接
}
