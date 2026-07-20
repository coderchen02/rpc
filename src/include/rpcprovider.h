#pragma once
#include "google/protobuf/service.h"
#include <muduo/net/TcpServer.h>
#include <muduo/net/EventLoop.h>
#include <muduo/net/InetAddress.h>
#include <muduo/net/TcpConnection.h>
#include <string>
#include <functional>
#include <google/protobuf/descriptor.h>
#include <mutex>
#include <unordered_map>

//RpcProvider = RPC 服务端的管家 + 网络服务器 + 方法调度器
// 框架提供的专门发布rpc服务的网络对象类
class RpcProvider
{
public:
    // 这里是框架提供给外部使用的，可以发布rpc方法的函数接口
    void NotifyService(google::protobuf::Service *service);

    // 启动rpc服务节点，开始提供rpc远程网络调用服务
    void Run();

private:
    // 组合EventLoop
    muduo::net::EventLoop m_eventLoop;

    // service服务类型信息 服务信息结构体：一个服务 + 它的所有方法
    // ServiceInfo 是 “一个服务的信息”
    struct ServiceInfo
    {
        google::protobuf::Service *m_service; // 保存服务对象
        std::unordered_map<std::string, const google::protobuf::MethodDescriptor*> m_methodMap; // 保存服务方法
    };
    // 存储注册成功的服务对象和其服务方法的所有信息 
    //m_serviceMap 是 “所有服务的注册表”。
    std::unordered_map<std::string, ServiceInfo> m_serviceMap;
    // 已完成请求的内存级响应缓存：service/method/request_id -> serialized response。
    // 它只能辅助短时间重复请求去重，不能替代支付/下单等业务持久化幂等。
    std::mutex m_requestCacheMutex;
    std::unordered_map<std::string, std::string> m_requestCache;
    /* 内存结构
    m_serviceMap （档案柜）
    ├── key: "UserService"
    │   value: ServiceInfo （学生卡）
    │       ├─ m_service: UserService对象
    │       └─ m_methodMap: { Login, Register }
    │
    ├── key: "OrderService"
    │   value: ServiceInfo
    │       ├─ m_service: OrderService对象
    │       └─ m_methodMap: { Create, Pay, Cancel }
    │   
    └── key: "FriendService"
        value: ServiceInfo
           ├─ m_service: FriendService对象
            └─ m_methodMap: { AddFriend, DelFriend }
    客户端请求来了：
    “我要调用 UserService/Login”
    去 m_serviceMap 找 key = "UserService"
    拿到对应的 ServiceInfo
    在 ServiceInfo 的 m_methodMap 找 "Login" 方法
    */
    // 新的socket连接回调
    void OnConnection(const muduo::net::TcpConnectionPtr&);
    // 已建立连接用户的读写事件回调
    void OnMessage(const muduo::net::TcpConnectionPtr&, muduo::net::Buffer*, muduo::Timestamp);
    // Closure的回调操作，用于序列化rpc的响应和网络发送
    void SendRpcResponse(const muduo::net::TcpConnectionPtr&, google::protobuf::Message*, std::string);
};
