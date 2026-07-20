#pragma once

#include "rpcendpoint.h"
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

// 负载均衡器只负责从服务实例快照中选择一个目标实例。
// service_key用于给轮询等有状态策略区分不同服务方法。
class LoadBalancer
{
public:
    virtual ~LoadBalancer() {}
    virtual bool Select(const std::string &service_key,
                        const std::vector<RpcEndpoint> &endpoints,
                        RpcEndpoint *selected,
                        std::string *errmsg) = 0;
};

class WeightedRandomLoadBalancer : public LoadBalancer
{
public:
    bool Select(const std::string &service_key,
                const std::vector<RpcEndpoint> &endpoints,
                RpcEndpoint *selected,
                std::string *errmsg) override;
};

class RoundRobinLoadBalancer : public LoadBalancer
{
public:
    bool Select(const std::string &service_key,
                const std::vector<RpcEndpoint> &endpoints,
                RpcEndpoint *selected,
                std::string *errmsg) override;

private:
    std::mutex m_mutex;
    std::unordered_map<std::string, size_t> m_indexMap;
};

class LoadBalancerManager
{
public:
    static LoadBalancerManager& GetInstance();

    bool Select(const std::string &service_key,
                const std::vector<RpcEndpoint> &endpoints,
                RpcEndpoint *selected,
                std::string *errmsg);

private:
    LoadBalancerManager();
    LoadBalancerManager(const LoadBalancerManager&) = delete;
    LoadBalancerManager& operator=(const LoadBalancerManager&) = delete;

    std::unique_ptr<LoadBalancer> m_loadBalancer;
};
