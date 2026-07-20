#include "rpcclientpolicy.h"
#include "mprpcapplication.h"
#include <cstdlib>

RpcClientPolicy& RpcClientPolicy::GetInstance()
{
    static RpcClientPolicy instance;
    return instance;
}

RpcClientPolicy::RpcClientPolicy()
{
    m_recvTimeoutMs = LoadIntConfig("rpcclientrecvtimeoutms", 3000);
    m_maxAttempts = LoadIntConfig("rpcclientmaxattempts", 2);
    m_retryEnable = LoadBoolConfig("rpcclientretryenable", false);
}

int RpcClientPolicy::RecvTimeoutMs() const
{
    return m_recvTimeoutMs;
}

int RpcClientPolicy::MaxAttempts(const std::string &service_name, const std::string &method_name) const
{
    if (!m_retryEnable || !IsIdempotent(service_name, method_name))
    {
        return 1;
    }

    return m_maxAttempts > 0 ? m_maxAttempts : 1;
}

bool RpcClientPolicy::IsIdempotent(const std::string &service_name, const std::string &method_name) const
{
    std::string key = "rpcmethod." + service_name + "." + method_name;
    std::string value = MprpcApplication::GetInstance().GetConfig().Load(key);
    return value == "idempotent";
}

int RpcClientPolicy::LoadIntConfig(const std::string &key, int default_value) const
{
    std::string value = MprpcApplication::GetInstance().GetConfig().Load(key);
    if (value.empty())
    {
        return default_value;
    }

    int result = atoi(value.c_str());
    return result > 0 ? result : default_value;
}

bool RpcClientPolicy::LoadBoolConfig(const std::string &key, bool default_value) const
{
    std::string value = MprpcApplication::GetInstance().GetConfig().Load(key);
    if (value.empty())
    {
        return default_value;
    }

    return value == "true" || value == "1" || value == "yes";
}
