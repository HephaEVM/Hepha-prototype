#include "witness_decode.hpp"
#include <iostream>
#include <random>
evmc::bytes legacy(std::string s){
 if(s.starts_with("0x"))s.erase(0,2);if(s.size()%2)s="0"+s;
 evmc::bytes b;for(size_t i=0;i<s.size();i+=2)b.push_back(static_cast<uint8_t>(std::stoul(s.substr(i,2),nullptr,16)));
 return b;
}
int main(){
 std::mt19937_64 rng{361203};const char* alphabet="0123456789abcdefABCDEF";
 for(unsigned n=0;n<4096;++n){
  std::string s;for(size_t j=0;j<n%514;++j)s+=alphabet[rng()%22];
  if(n%2)s="0x"+s;
  if(legacy(s)!=hepha::witness::decode(s))return 1;
 }
 for(auto s:{"g","0xq0","01-2","0x1z"}){
  try{hepha::witness::decode(s);return 2;}catch(const std::runtime_error&){}
 }
 std::cout<<"validated 4096 hexadecimal fixture cases and malformed input rejection\n";
}
