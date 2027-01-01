// The device of 1,000 Fields, apart because it takes the compiler longest. MIT.
#include "Opened.hpp"

namespace {
constexpr telemetry::Model model{wire_cost::opened::fields<1000>()};
}

std::unique_ptr<wire_cost::Device> wire_cost::makeThousand(Line line, bool modbusMap)
{
	return opened::make<model>(line, modbusMap);
}
