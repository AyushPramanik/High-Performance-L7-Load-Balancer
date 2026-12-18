#include "loadbalancer/balancer/balancer.hpp"
#include <stdexcept>
namespace lb {
BackendPtr RoundRobin::select(std::string_view) {
  const auto& bs=pool_.backends(); if(bs.empty()) return {};
  auto start=cursor_.fetch_add(1,std::memory_order_relaxed)%bs.size();
  for(std::size_t i=0;i<bs.size();++i) { auto b=bs[(start+i)%bs.size()]; if(b->healthy.load(std::memory_order_relaxed)) return b; }
  return {};
}
std::unique_ptr<Balancer> make_balancer(const std::string& algorithm,const BackendPool& pool) {
  if(algorithm=="round_robin") return std::make_unique<RoundRobin>(pool);
  throw std::invalid_argument("algorithm not implemented: "+algorithm);
}
}
