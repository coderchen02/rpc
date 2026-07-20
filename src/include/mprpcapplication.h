#pragma once

#include "mprpcconfig.h"
#include "mprpcchannel.h"
#include "mprpccontroller.h"
/*
    整个 RPC 框架的应用入口与全局管理核心，负责框架的初始化、全局配置持有、生命周期管理等核心能力，
是连接业务代码与 RPC 框架底层的 “总控模块
*/
// mprpc框架的基础类，负责框架的一些初始化操作
class MprpcApplication
{
    /*
    这里有个刚开始不好理解的地方：为什么要设计成getinstance函数获取返回的类对象，然后再调用init函数进行初始化，而不是直接在main函数中创建一个MprpcApplication对象来调用init函数呢？
    因为 Init 不是静态成员函数，它是普通成员函数，所以必须通过对象来调用它。而 GetInstance 是静态成员函数，可以直接通过类名调用，
    返回一个 MprpcApplication 对象的引用。这样设计的好处是确保了 MprpcApplication 类只能有一个实例（单例模式），并且可以在任何地方通过 GetInstance() 来访问这个实例，而不需要担心对象的生命周期和作用域问题。
    这个类设计成了单例模式：
    1.构造函数是私有的
    2。你不能自己 new 对象
    3.只能通过 GetInstance() 获取唯一的那个对象
    4.作用就是给你返回框架唯一的实例
    */
public:
    // 框架初始化接口：接收命令行参数（如指定配置文件路径）
    static void Init(int argc, char **argv);
    // 单例获取接口（全局唯一实例）
    static MprpcApplication& GetInstance();
    // 全局配置获取接口：给业务/框架其他模块提供配置项（如zk地址、服务端口）
    static MprpcConfig& GetConfig();
private:
    // 全局配置对象（持有解析后的test.conf配置）
    static MprpcConfig m_config;

    MprpcApplication(){}
    // 禁止拷贝/赋值：避免单例被复制
    MprpcApplication(const MprpcApplication&) = delete;
    MprpcApplication(MprpcApplication&&) = delete;
};