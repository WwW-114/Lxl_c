#include "DirectedGraph.h"

#include <algorithm>
#include <functional>

namespace deadlock {
  int DirectedGraph::addNode() {
    const int id = static_cast<int>(adj_.size());
    adj_.emplace_back();
    return id;
  }

  int DirectedGraph::nodeCount() const {
    return static_cast<int>(adj_.size());
  }

  bool DirectedGraph::hasNode(int nodeId) const {
    return nodeId >= 0 && nodeId < static_cast<int>(adj_.size());
  }

  bool DirectedGraph::addEdge(int from, int to) {
    if (!hasNode(from) || !hasNode(to)) {
      return false;
    }

    auto &out = adj_[static_cast<std::size_t>(from)];
    if (std::find(out.begin(), out.end(), to) != out.end()) {
      return false;
    }

    out.emplace_back(to);
    return true;
  }

  bool DirectedGraph::removeEdge(int from, int to) {
    if (!hasNode(from) || !hasNode(to)) {
      return false;
    }

    auto &out = adj_[static_cast<std::size_t>(from)];
    auto it = std::find(out.begin(), out.end(), to);

    if (it == out.end()) {
      return false;
    }

    out.erase(it);
    return true;
  }

  bool DirectedGraph::hasEdge(int from, int to) const {
    if (!hasNode(from) || !hasNode(to)) {
      return false;
    }

    const auto &out = adj_[static_cast<std::size_t>(from)];
    return std::find(out.begin(), out.end(), to) != out.end();
  }

  std::size_t DirectedGraph::edgeCount() const {
    std::size_t count = 0;
    for (const auto& out : adj_) {
        count += out.size();
    }
    return count;
  }

  const std::vector<int>& DirectedGraph::neighbors(int nodeId) const {
    return adj_.at(static_cast<std::size_t>(nodeId));
  }

  std::vector<std::vector<int>> DirectedGraph::findCycles() const {
    const int n = nodeCount();

    std::vector<int> colors(static_cast<std::size_t>(n), 0);
    std::vector<int> path;
    std::vector<std::vector<int>> cycles;

    std::function<void(int)> dfs = [&](int u) {
      colors[static_cast<std::size_t>(u)] = 1;
      path.push_back(u);

      for(int v : adj_[static_cast<std::size_t>(u)]) {
        int vColor = colors[static_cast<std::size_t>(v)];

        if (vColor == 0) {
          dfs(v);
        } else if(vColor == 1) {
          auto it = std::find(path.begin(), path.end(), v);
          cycles.emplace_back(it, path.end());
        }
      }

      path.pop_back();
      colors[static_cast<std::size_t>(u)] = 2;
    };

    for(int i = 0; i < n; ++i) {
      if (colors[static_cast<std::size_t>(i)] == 0) {
        dfs(i);
      }
    }
    
    return cycles;
  }
  
  bool DirectedGraph::hasCycle() const {
    return !findCycles().empty();
  }

  void DirectedGraph::clear() {
    adj_.clear();
  }
}
