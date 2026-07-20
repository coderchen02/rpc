#pragma once

#include "rpcendpoint.h"
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

enum EndpointHealthState
{
    HEALTHY,
    SUSPECT,
    EJECTED
};

struct EndpointHealthInfo
{
    EndpointHealthState state = HEALTHY;
    int consecutive_failures = 0;
    int consecutive_successes = 0;
    int ejection_count = 0;
    int64_t ejected_until_ms = 0;
};

// HealthTracker维护客户端本地的被动健康状态。
// 它根据真实RPC调用结果摘除坏节点，不依赖ZooKeeper主动探测。
class HealthTracker
{
public:
    static HealthTracker& GetInstance();

    std::vector<RpcEndpoint> FilterAvailable(const std::string &service_key,
                                             const std::vector<RpcEndpoint> &endpoints);

    void ReportSuccess(const std::string &service_key, const RpcEndpoint &endpoint);
    void ReportFailure(const std::string &service_key, const RpcEndpoint &endpoint);

private:
    HealthTracker();
    HealthTracker(const HealthTracker&) = delete;
    HealthTracker& operator=(const HealthTracker&) = delete;

    std::string BuildEndpointKey(const std::string &service_key, const RpcEndpoint &endpoint);
    int64_t NowMs();

    std::mutex m_mutex;
    std::unordered_map<std::string, EndpointHealthInfo> m_healthMap;
    int m_failureThreshold;
    int64_t m_ejectBaseMs;
    int64_t m_ejectMaxMs;
};
