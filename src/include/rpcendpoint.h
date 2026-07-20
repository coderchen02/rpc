#pragma once

#include <cstdint>
#include <string>

// RPC服务实例的本地表示，对应ZooKeeper中一个instance-xxx节点的数据。
// 负载均衡、健康检查、连接池都会围绕这个结构扩展。
struct RpcEndpoint
{
    std::string ip;
    uint16_t port = 0;
    int weight = 100;
    std::string status = "ready";
    std::string service;
    std::string method;
    std::string protocol;
    std::string version;
    std::string env;
    std::string group;
    std::string region;
    std::string zone;
    int64_t start_time = 0;
    int pid = 0;
    std::string raw_data;
};
