#ifndef DEADLOCK_DETECT_DIRECTED_GRAPH_H
#define DEADLOCK_DETECT_DIRECTED_GRAPH_H

#include <cstddef>
#include <vector>

namespace deadlock {

// ============================================================
// 通用有向图（邻接表实现，学习用途，非生产级）
//
// 只负责图本身的数据结构和操作，不关心“线程 / 锁 / 死锁”等业务语义：
//   - 顶点编号由 addNode() 顺序分配，范围 [0, nodeCount())
//   - 边由 addEdge(from, to) 添加，保存在邻接表中并自动去重
//   - findCycles() 用 DFS 三色标记找出有向环
//
// 注意：
//   - 本类本身不加锁，不是线程安全的；多线程使用时由调用方
//     （如 DeadlockDetector 的 tableMutex_）保证对图的互斥访问；
//   - findCycles() 返回 DFS 过程中由“回边”发现的简单环，
//     每个环按边的方向排列，末尾不重复首顶点；
//   - 删边使用 std::find + erase，学习优先，不追求大规模图性能。
// ============================================================
  class DirectedGraph {
  public:
    DirectedGraph() = default;

    // 顶点操作
    int addNode();                  // 新增一个顶点并返回其编号
    int nodeCount() const;          // 顶点数量
    bool hasNode(int nodeId) const; // 顶点是否存在

    // 边操作
    // 成功新增边返回 true；顶点不存在或边已存在返回 false
    bool addEdge(int from, int to);
    // 成功删除边返回 true；顶点不存在或边不存在返回 false
    bool removeEdge(int from, int to);
    bool hasEdge(int from, int to) const;
    std::size_t edgeCount() const;

    // 邻接表只读访问：返回 from 的所有出边终点。
    // nodeId 非法时抛出 std::out_of_range（内部使用 vector::at）
    const std::vector<int>& neighbors(int nodeId) const;

    // 环检测
    // 返回所有找到的有向环；每个元素是一个环上的顶点序列
    std::vector<std::vector<int>> findCycles() const;
    bool hasCycle() const;

    // 清空所有顶点和边
    void clear();
    
  private:
    std::vector<std::vector<int>> adj_;
  };
}

#endif
