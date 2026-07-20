#pragma once

#include "rpcendpoint.h"
#include "zookeeperutil.h"
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

// ServiceCenter负责维护客户端本地服务实例缓存。
// RPC调用热路径只读缓存；ZooKeeper只在首次访问和watcher变更时参与刷新。
class ServiceCenter
{
public:
    static ServiceCenter& GetInstance();

    // 根据服务和方法返回本地实例快照；缓存未命中时会同步拉取ZooKeeper。
    bool GetEndpoints(const std::string &service_name,
                      const std::string &method_name,
                      std::vector<RpcEndpoint> *endpoints,
                      std::string *errmsg);

private:
    ServiceCenter();
    ServiceCenter(const ServiceCenter&) = delete;
    ServiceCenter& operator=(const ServiceCenter&) = delete;

    static void ProvidersWatcher(zhandle_t *zh, int type, int state, const char *path, void *watcherCtx);
    static void InstanceDataWatcher(zhandle_t *zh, int type, int state, const char *path, void *watcherCtx);

    bool RefreshService(const std::string &service_name, const std::string &method_name);
    bool RefreshByProvidersPath(const std::string &providers_path);
    bool RefreshByInstancePath(const std::string &instance_path);
    bool ParseEndpoint(const std::string &data, RpcEndpoint *endpoint);

    std::string BuildServiceKey(const std::string &service_name, const std::string &method_name);
    std::string BuildProvidersPath(const std::string &service_name, const std::string &method_name);

    ZkClient m_zkCli;
    std::mutex m_mutex;
    std::unordered_map<std::string, std::vector<RpcEndpoint>> m_endpointCache;
};
