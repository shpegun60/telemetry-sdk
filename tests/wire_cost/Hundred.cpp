// The device of 100 Fields. MIT.
#include "Opened.hpp"

namespace {
constexpr telemetry::Model model{wire_cost::opened::fields<100>()};
}

std::unique_ptr<wire_cost::Device> wire_cost::makeHundred(Line line, bool modbusMap)
{
	return opened::make<model>(line, modbusMap);
}
