#pragma once

#include "Semantic.h"
#include <iosfwd>

namespace Semantic {
    void WriteTables(std::ostream& out, const Context& context, std::string_view source,
                     std::string_view treeLink);
}
