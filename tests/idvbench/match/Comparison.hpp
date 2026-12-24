#pragma once
// Stand-in for the mapped control file. The replay always asks for NNAO.
#include "Mocks.hpp"
namespace dxmt {
struct ComparisonControl {
  uint32_t contactRequest() const { return 0x04026402u; }
};
}
