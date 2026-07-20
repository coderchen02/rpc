#include "loadbalancer.h"
#include "mprpcapplication.h"
#include <cstdlib>
#include <ctime>
#include <unistd.h>

namespace
{
std::vector<RpcEndpoint> GetReadyEndpoints(const std::vector<RpcEndpoint> &endpoints)
{
    std::vector<RpcEndpoint> ready_endpoints;
    for (const auto &endpoint : endpoints)
    {
        // 当前只选择ready实例；后续健康摘除会把异常实例标记为ejected/suspect。
        if (endpoint.status == "ready")
        {
            ready_endpoints.push_back(endpoint);
        }
    }
    return ready_endpoints;
}

void SetLoadBalanceFailed(const std::string &service_key, std::string *errmsg)
{
    if (errmsg != nullptr)
    {
        *errmsg = service_key + " has no ready provider!";
    }
}
}

bool WeightedRandomLoadBalancer::Select(const std::string &service_key,
                                        const std::vector<RpcEndpoint> &endpoints,
                                        RpcEndpoint *selected,
                                        std::string *errmsg)
{
    std::vector<RpcEndpoint> ready_endpoints = GetReadyEndpoints(endpoints);
    int total_weight = 0;
    for (const auto &endpoint : ready_endpoints)
    {
        total_weight += endpoint.weight > 0 ? endpoint.weight : 1;
    }

    if (selected == nullptr || ready_endpoints.empty() || total_weight <= 0)
    {
        SetLoadBalanceFailed(service_key, errmsg);
        return false;
    }

    static bool rand_seeded = false;
    if (!rand_seeded)
    {
        srand(static_cast<unsigned int>(time(nullptr) ^ getpid()));
        rand_seeded = true;
    }

    int offset = rand() % total_weight;
    for (const auto &endpoint : ready_endpoints)
    {
        int weight = endpoint.weight > 0 ? endpoint.weight : 1;
        if (offset < weight)
        {
            *selected = endpoint;
            return true;
        }
        offset -= weight;
    }

    *selected = ready_endpoints.back();
    return true;
}

bool RoundRobinLoadBalancer::Select(const std::string &service_key,
                                    const std::vector<RpcEndpoint> &endpoints,
                                    RpcEndpoint *selected,
                                    std::string *errmsg)
{
    std::vector<RpcEndpoint> ready_endpoints = GetReadyEndpoints(endpoints);
    if (selected == nullptr || ready_endpoints.empty())
    {
        SetLoadBalanceFailed(service_key, errmsg);
        return false;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    size_t &index = m_indexMap[service_key];
    *selected = ready_endpoints[index % ready_endpoints.size()];
    ++index;
    return true;
}

LoadBalancerManager& LoadBalancerManager::GetInstance()
{
    static LoadBalancerManager instance;
    return instance;
}

LoadBalancerManager::LoadBalancerManager()
{
    std::string policy = MprpcApplication::GetInstance().GetConfig().Load("rpcclientloadbalance");
    if (policy == "round_robin")
    {
        m_loadBalancer.reset(new RoundRobinLoadBalancer());
    }
    else
    {
        // 默认使用加权随机，兼容上一阶段的行为。
        m_loadBalancer.reset(new WeightedRandomLoadBalancer());
    }
}

bool LoadBalancerManager::Select(const std::string &service_key,
                                 const std::vector<RpcEndpoint> &endpoints,
                                 RpcEndpoint *selected,
                                 std::string *errmsg)
{
    return m_loadBalancer->Select(service_key, endpoints, selected, errmsg);
}
