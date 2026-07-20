#include "healthtracker.h"
#include "mprpcapplication.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>

namespace
{
int LoadIntConfig(const std::string &key, int default_value)
{
    std::string value = MprpcApplication::GetInstance().GetConfig().Load(key);
    if (value.empty())
    {
        return default_value;
    }

    int result = atoi(value.c_str());
    return result > 0 ? result : default_value;
}
}

HealthTracker& HealthTracker::GetInstance()
{
    static HealthTracker instance;
    return instance;
}

HealthTracker::HealthTracker()
{
    m_failureThreshold = LoadIntConfig("rpcclientfailurethreshold", 3);
    m_ejectBaseMs = LoadIntConfig("rpcclientejectbasems", 10000);
    m_ejectMaxMs = LoadIntConfig("rpcclientejectmaxms", 60000);
}

std::vector<RpcEndpoint> HealthTracker::FilterAvailable(const std::string &service_key,
                                                        const std::vector<RpcEndpoint> &endpoints)
{
    std::vector<RpcEndpoint> available;
    int64_t now_ms = NowMs();

    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto &endpoint : endpoints)
    {
        std::string endpoint_key = BuildEndpointKey(service_key, endpoint);
        auto it = m_healthMap.find(endpoint_key);
        if (it == m_healthMap.end())
        {
            available.push_back(endpoint);
            continue;
        }

        EndpointHealthInfo &info = it->second;
        if (info.state != EJECTED)
        {
            available.push_back(endpoint);
            continue;
        }

        // 摘除时间到期后允许重新进入候选列表，相当于一次轻量半开探测。
        if (now_ms >= info.ejected_until_ms)
        {
            available.push_back(endpoint);
        }
    }

    return available;
}

void HealthTracker::ReportSuccess(const std::string &service_key, const RpcEndpoint &endpoint)
{
    std::string endpoint_key = BuildEndpointKey(service_key, endpoint);

    std::lock_guard<std::mutex> lock(m_mutex);
    EndpointHealthInfo &info = m_healthMap[endpoint_key];
    info.state = HEALTHY;
    info.consecutive_failures = 0;
    ++info.consecutive_successes;
    info.ejection_count = 0;
    info.ejected_until_ms = 0;
}

void HealthTracker::ReportFailure(const std::string &service_key, const RpcEndpoint &endpoint)
{
    std::string endpoint_key = BuildEndpointKey(service_key, endpoint);
    int64_t now_ms = NowMs();

    std::lock_guard<std::mutex> lock(m_mutex);
    EndpointHealthInfo &info = m_healthMap[endpoint_key];
    ++info.consecutive_failures;
    info.consecutive_successes = 0;

    if (info.consecutive_failures >= m_failureThreshold)
    {
        info.state = EJECTED;
        ++info.ejection_count;

        int64_t eject_ms = m_ejectBaseMs * info.ejection_count;
        eject_ms = std::min(eject_ms, m_ejectMaxMs);
        info.ejected_until_ms = now_ms + eject_ms;

        std::cout << "endpoint ejected key:" << endpoint_key
                  << " failures:" << info.consecutive_failures
                  << " eject_ms:" << eject_ms << std::endl;
    }
    else
    {
        info.state = SUSPECT;
    }
}

std::string HealthTracker::BuildEndpointKey(const std::string &service_key, const RpcEndpoint &endpoint)
{
    return service_key + "@" + endpoint.ip + ":" + std::to_string(endpoint.port);
}

int64_t HealthTracker::NowMs()
{
    auto now = std::chrono::system_clock::now();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
}
