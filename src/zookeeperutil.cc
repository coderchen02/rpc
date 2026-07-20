#include "zookeeperutil.h"
#include "mprpcapplication.h"
#include <semaphore.h>
#include <iostream>
#include <cstring>

// 全局的watcher观察器   zkserver给zkclient的通知
void global_watcher(zhandle_t *zh, int type,
                   int state, const char *path, void *watcherCtx)
{
    if (type == ZOO_SESSION_EVENT)  // 回调的消息类型是和会话相关的消息类型
	{
		if (state == ZOO_CONNECTED_STATE)  // zkclient和zkserver连接成功
		{
			sem_t *sem = (sem_t*)zoo_get_context(zh);
            if (sem != nullptr)
            {
                sem_post(sem);
            }
		}
	}
}

ZkClient::ZkClient() : m_zhandle(nullptr)
{
}

ZkClient::~ZkClient()
{
    if (m_zhandle != nullptr)
    {
        zookeeper_close(m_zhandle); // 关闭句柄，释放资源  MySQL_Conn
    }
}

// 连接zkserver
void ZkClient::Start()
{
    std::string host = MprpcApplication::GetInstance().GetConfig().Load("zookeeperip");
    std::string port = MprpcApplication::GetInstance().GetConfig().Load("zookeeperport");
    std::string connstr = host + ":" + port;
    
	/*
	zookeeper_mt：多线程版本
	zookeeper的API客户端程序提供了三个线程
	API调用线程 
	网络I/O线程  pthread_create  poll
	watcher回调线程 pthread_create
	*/
    m_zhandle = zookeeper_init(connstr.c_str(), global_watcher, 30000, nullptr, nullptr, 0);
    if (nullptr == m_zhandle) 
    {
        std::cout << "zookeeper_init error!" << std::endl;
        exit(EXIT_FAILURE);
    }

    sem_t sem;
    sem_init(&sem, 0, 0);
    zoo_set_context(m_zhandle, &sem);

    sem_wait(&sem);
    zoo_set_context(m_zhandle, nullptr);
    std::cout << "zookeeper_init success!" << std::endl;
}

void ZkClient::Create(const char *path, const char *data, int datalen, int state)
{
    char path_buffer[512] = {0};
    int bufferlen = sizeof(path_buffer);
    int flag;
	// 先判断path表示的znode节点是否存在，如果存在，就不再重复创建了
	flag = zoo_exists(m_zhandle, path, 0, nullptr);
	if (ZNONODE == flag) // 表示path的znode节点不存在
	{
		// 创建指定path的znode节点了
		flag = zoo_create(m_zhandle, path, data, datalen,
			&ZOO_OPEN_ACL_UNSAFE, state, path_buffer, bufferlen);
		if (flag == ZOK)
		{
			std::cout << "znode create success... path:" << path_buffer << std::endl;
		}
		else
		{
			std::cout << "flag:" << flag << std::endl;
			std::cout << "znode create error... path:" << path << std::endl;
			exit(EXIT_FAILURE);
		}
	}
}

void ZkClient::CreateRecursive(const std::string &path)
{
    if (path.empty() || path[0] != '/')
    {
        return;
    }

    // ZooKeeper不能一次性创建多级路径，这里逐级创建永久父节点。
    size_t pos = 1;
    while (pos <= path.size())
    {
        pos = path.find('/', pos);
        std::string sub_path = path.substr(0, pos);
        if (!sub_path.empty())
        {
            Create(sub_path.c_str(), nullptr, 0);
        }

        if (pos == std::string::npos)
        {
            break;
        }
        ++pos;
    }
}

// 根据指定的path，获取znode节点的值
std::string ZkClient::GetData(const char *path)
{
    return GetData(path, nullptr, nullptr);
}

std::string ZkClient::GetData(const char *path, watcher_fn watcher, void *watcherCtx)
{
    char buffer[1024] = {0};
	int bufferlen = sizeof(buffer);
	int flag = ZOK;
    if (watcher != nullptr)
    {
        flag = zoo_wget(m_zhandle, path, watcher, watcherCtx, buffer, &bufferlen, nullptr);
    }
    else
    {
        flag = zoo_get(m_zhandle, path, 0, buffer, &bufferlen, nullptr);
    }

	if (flag != ZOK)
	{
		std::cout << "get znode error... path:" << path << std::endl;
		return "";
	}
	else
	{
        // znode数据不是C字符串，必须按ZooKeeper返回的真实长度构造string。
		return std::string(buffer, bufferlen);
	}
}

std::vector<std::string> ZkClient::GetChildren(const char *path)
{
    std::vector<std::string> children;
    GetChildren(path, &children, nullptr, nullptr);
    return children;
}

std::vector<std::string> ZkClient::GetChildren(const char *path, watcher_fn watcher, void *watcherCtx)
{
    std::vector<std::string> children;
    GetChildren(path, &children, watcher, watcherCtx);
    return children;
}

bool ZkClient::GetChildren(const char *path, std::vector<std::string> *children, watcher_fn watcher, void *watcherCtx)
{
    if (children == nullptr)
    {
        return false;
    }

    children->clear();
    String_vector child_nodes;
    std::memset(&child_nodes, 0, sizeof(child_nodes));

    int flag = ZOK;
    if (watcher != nullptr)
    {
        flag = zoo_wget_children(m_zhandle, path, watcher, watcherCtx, &child_nodes);
    }
    else
    {
        flag = zoo_get_children(m_zhandle, path, 0, &child_nodes);
    }

    if (flag != ZOK)
    {
        std::cout << "get znode children error... path:" << path << std::endl;
        return false;
    }

    for (int i = 0; i < child_nodes.count; ++i)
    {
        children->emplace_back(child_nodes.data[i]);
    }
    deallocate_String_vector(&child_nodes);

    return true;
}
