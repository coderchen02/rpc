#include "servicecenter.h"
#include <cstdlib>
#include <iostream>
#include <unordered_map>

namespace
{
std::unordered_map<std::string, std::string> ParseMetadata(const std::string &data)
{
    std::unordered_map<std::string, std::string> result;
    size_t start = 0;

    while (start < data.size())
    {
        size_t end = data.find(';', start);
        std::string item = data.substr(start, end == std::string::npos ? std::string::npos : end - start);
        size_t equal_pos = item.find('=');
        if (equal_pos != std::string::npos)
        {
            result[item.substr(0, equal_pos)] = item.substr(equal_pos + 1);
        }

        if (end == std::string::npos)
        {
            break;
        }
        start = end + 1;
    }

    return result;
}

std::string GetMetadataValue(const std::unordered_map<std::string, std::string> &metadata,
                             const std::string &key)
{
    auto it = metadata.find(key);
    return it == metadata.end() ? "" : it->second;
}
}

ServiceCenter& ServiceCenter::GetInstance()
{
    static ServiceCenter instance;
    return instance;
}

ServiceCenter::ServiceCenter()
{
    m_zkCli.Start();
}

bool ServiceCenter::GetEndpoints(const std::string &service_name,
                                 const std::string &method_name,
                                 std::vector<RpcEndpoint> *endpoints,
                                 std::string *errmsg)
{
    if (endpoints == nullptr)
    {
        if (errmsg != nullptr)
        {
            *errmsg = "endpoint output parameter is null!";
        }
        return false;
    }

    std::string service_key = BuildServiceKey(service_name, method_name);
    endpoints->clear();

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_endpointCache.find(service_key);
        if (it != m_endpointCache.end())
        {
            *endpoints = it->second;
        }
    }

    if (endpoints->empty())
    {
        // 首次访问缓存未命中时同步拉取，并在拉取children时注册watcher。
        RefreshService(service_name, method_name);
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_endpointCache.find(service_key);
        if (it != m_endpointCache.end())
        {
            *endpoints = it->second;
        }
    }

    if (endpoints->empty())
    {
        if (errmsg != nullptr)
        {
            *errmsg = "/" + service_name + "/" + method_name + "/providers has no provider!";
        }
        return false;
    }

    return true;
}

void ServiceCenter::ProvidersWatcher(zhandle_t *zh, int type, int state, const char *path, void *watcherCtx)
{
    if (watcherCtx == nullptr || path == nullptr)
    {
        return;
    }

    if (type == ZOO_CHILD_EVENT && state == ZOO_CONNECTED_STATE)
    {
        ServiceCenter *service_center = static_cast<ServiceCenter*>(watcherCtx);
        service_center->RefreshByProvidersPath(path);
    }
}

void ServiceCenter::InstanceDataWatcher(zhandle_t *zh, int type, int state, const char *path, void *watcherCtx)
{
    if (watcherCtx == nullptr || path == nullptr)
    {
        return;
    }

    if ((type == ZOO_CHANGED_EVENT || type == ZOO_DELETED_EVENT) && state == ZOO_CONNECTED_STATE)
    {
        ServiceCenter *service_center = static_cast<ServiceCenter*>(watcherCtx);
        service_center->RefreshByInstancePath(path);
    }
}

bool ServiceCenter::RefreshService(const std::string &service_name, const std::string &method_name)
{
    std::string service_key = BuildServiceKey(service_name, method_name);
    std::string providers_path = BuildProvidersPath(service_name, method_name);

    std::vector<std::string> children;
    if (!m_zkCli.GetChildren(providers_path.c_str(), &children, ProvidersWatcher, this))
    {
        // ZooKeeper短暂异常时保留旧缓存，避免控制面抖动直接影响RPC热路径。
        std::cout << "refresh endpoint cache failed, keep old cache path:" << providers_path << std::endl;
        return false;
    }

    std::vector<RpcEndpoint> endpoints;

    for (const std::string &child : children)
    {
        std::string instance_path = providers_path + "/" + child;
        std::string instance_data = m_zkCli.GetData(instance_path.c_str(), InstanceDataWatcher, this);
        RpcEndpoint endpoint;
        if (ParseEndpoint(instance_data, &endpoint))
        {
            endpoints.push_back(endpoint);
        }
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        // 用新快照整体替换旧缓存，避免调用方读到半更新状态。
        m_endpointCache[service_key] = endpoints;
    }

    std::cout << "refresh endpoint cache path:" << providers_path
              << " size:" << endpoints.size() << std::endl;
    return !endpoints.empty();
}

bool ServiceCenter::RefreshByProvidersPath(const std::string &providers_path)
{
    const std::string suffix = "/providers";
    if (providers_path.size() <= suffix.size() ||
        providers_path.substr(providers_path.size() - suffix.size()) != suffix)
    {
        return false;
    }

    std::string service_method = providers_path.substr(1, providers_path.size() - suffix.size() - 1);
    size_t split_pos = service_method.find('/');
    if (split_pos == std::string::npos)
    {
        return false;
    }

    std::string service_name = service_method.substr(0, split_pos);
    std::string method_name = service_method.substr(split_pos + 1);
    return RefreshService(service_name, method_name);
}

bool ServiceCenter::RefreshByInstancePath(const std::string &instance_path)
{
    size_t split_pos = instance_path.rfind('/');
    if (split_pos == std::string::npos)
    {
        return false;
    }

    std::string providers_path = instance_path.substr(0, split_pos);
    return RefreshByProvidersPath(providers_path);
}

bool ServiceCenter::ParseEndpoint(const std::string &data, RpcEndpoint *endpoint)
{
    auto metadata = ParseMetadata(data);
    std::string ip = GetMetadataValue(metadata, "ip");
    std::string port = GetMetadataValue(metadata, "port");
    if (ip.empty() || port.empty())
    {
        return false;
    }

    endpoint->ip = ip;
    endpoint->port = static_cast<uint16_t>(atoi(port.c_str()));
    endpoint->raw_data = data;

    std::string weight = GetMetadataValue(metadata, "weight");
    if (!weight.empty())
    {
        endpoint->weight = atoi(weight.c_str());
        if (endpoint->weight <= 0)
        {
            endpoint->weight = 1;
        }
    }

    endpoint->status = GetMetadataValue(metadata, "status").empty()
        ? "ready"
        : GetMetadataValue(metadata, "status");
    endpoint->service = GetMetadataValue(metadata, "service");
    endpoint->method = GetMetadataValue(metadata, "method");
    endpoint->protocol = GetMetadataValue(metadata, "protocol");
    endpoint->version = GetMetadataValue(metadata, "version");
    endpoint->env = GetMetadataValue(metadata, "env");
    endpoint->group = GetMetadataValue(metadata, "group");
    endpoint->region = GetMetadataValue(metadata, "region");
    endpoint->zone = GetMetadataValue(metadata, "zone");

    std::string start_time = GetMetadataValue(metadata, "start_time");
    if (!start_time.empty())
    {
        endpoint->start_time = atoll(start_time.c_str());
    }

    std::string pid = GetMetadataValue(metadata, "pid");
    if (!pid.empty())
    {
        endpoint->pid = atoi(pid.c_str());
    }

    return endpoint->port != 0;
}

std::string ServiceCenter::BuildServiceKey(const std::string &service_name, const std::string &method_name)
{
    return service_name + "/" + method_name;
}

std::string ServiceCenter::BuildProvidersPath(const std::string &service_name, const std::string &method_name)
{
    return "/" + service_name + "/" + method_name + "/providers";
}
