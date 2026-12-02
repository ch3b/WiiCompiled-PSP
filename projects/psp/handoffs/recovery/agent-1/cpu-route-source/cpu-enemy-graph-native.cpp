#include "CpuEnemyGraph.hh"

bool LoadEnemyGraph(Kinoko::System::CpuEnemyGraph &graph, const Kinoko::System::MapdataEnemyRouteProbe &map) {
    return graph.load(map);
}
