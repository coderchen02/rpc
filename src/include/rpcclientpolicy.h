#pragma once

#include <string>

// 客户端调用策略：只保留当前阶段需要的超时和幂等重试配置。
class RpcClientPolicy
{
public:
    static RpcClientPolicy& GetInstance();

    int RecvTimeoutMs() const;
    int MaxAttempts(const std::string &service_name, const std::string &method_name) const;
    bool IsIdempotent(const std::string &service_name, const std::string &method_name) const;

private:
    RpcClientPolicy();
    RpcClientPolicy(const RpcClientPolicy&) = delete;
    RpcClientPolicy& operator=(const RpcClientPolicy&) = delete;

    int LoadIntConfig(const std::string &key, int default_value) const;
    bool LoadBoolConfig(const std::string &key, bool default_value) const;

    int m_recvTimeoutMs;
    int m_maxAttempts;
    bool m_retryEnable;
};
