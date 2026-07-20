#pragma once

#include <semaphore.h>
#include <zookeeper/zookeeper.h>
#include <string>
#include <vector>

// 封装的zk客户端类
class ZkClient
{
public:
    ZkClient();
    ~ZkClient();
    // zkclient启动连接zkserver
    void Start();
    // 在zkserver上根据指定的path创建znode节点
    void Create(const char *path, const char *data, int datalen, int state=0);
    // 根据参数指定的znode节点路径，或者znode节点的值
    std::string GetData(const char *path);
    // 获取节点数据并注册一次性watcher，用于感知weight/status等元信息变化
    std::string GetData(const char *path, watcher_fn watcher, void *watcherCtx);
    // 获取指定znode下面的所有子节点名称
    std::vector<std::string> GetChildren(const char *path);
    // 获取子节点并注册一次性watcher，ZooKeeper触发后需要业务层重新注册
    std::vector<std::string> GetChildren(const char *path, watcher_fn watcher, void *watcherCtx);
    // 返回值用于区分“查询失败”和“查询成功但没有子节点”
    bool GetChildren(const char *path, std::vector<std::string> *children, watcher_fn watcher, void *watcherCtx);
    // 递归创建永久父节点，便于注册多层服务发现路径
    void CreateRecursive(const std::string &path);
private:
    // zk的客户端句柄
    zhandle_t *m_zhandle;
};
