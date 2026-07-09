#pragma once

#include "janus/base/janus_base_export.h"

namespace janus::base {

// R1/T3.3:全局 QThreadPool 上限收口为 max(2, idealThreadCount-1)。
// BrowseModel 目录扫描与 CompareWindow 相似排序共用全局池,默认大小
// (idealThreadCount)会在两条重路径叠加时占满全部核挤压 UI 线程;
// 留一核给 UI,下限 2 保证扫描与哈希仍可并行。main() 启动早期调用一次。
JANUS_BASE_API void capGlobalThreadPool();

}  // namespace janus::base
