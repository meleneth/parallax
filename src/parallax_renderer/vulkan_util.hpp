#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>

#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace parallax::detail {
template<class T>
T structure(VkStructureType type) {
  T value{};
  value.sType=type;
  return value;
}
inline void check(VkResult result,const char* operation) {
  if(result!=VK_SUCCESS) throw std::runtime_error(std::string(operation)+": VkResult "+std::to_string(result));
}
template<class T,class Query>
std::vector<T> enumerate(Query query) {
  for(;;) {
    std::uint32_t count{};
    check(query(&count,static_cast<T*>(nullptr)),"enumerate count");
    std::vector<T> result(count);
    if(count==0U) return result;
    const auto status=query(&count,result.data());
    if(status==VK_INCOMPLETE) continue;
    check(status,"enumerate values");
    result.resize(count);
    return result;
  }
}
inline constexpr auto timeout=std::numeric_limits<std::uint64_t>::max();
} // namespace parallax::detail
