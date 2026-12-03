#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unordered_map>
#include <vector>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
using json=nlohmann::json;
using Region=json;
void require(bool ok){if(!ok)throw std::runtime_error("catalog check failed");}
bool recipe_enabled(const json&){return true;}
Region parse(const json& r){return r;}
#include "indexed_catalog.hpp"
uint64_t hash(const std::string& s){uint64_t h=14695981039346656037ULL;for(unsigned char c:s)h=(h^c)*1099511628211ULL;return h;}
int main(){
 auto path=(std::filesystem::temp_directory_path()/"hepha-catalog-check-XXXXXX").string();
 require(mkdtemp(path.data())!=nullptr);const auto base=path+"/catalog";
 const std::string code("\0b",2);const std::string collision="cd",payload="[{\"value\":7}]";
 {std::ofstream f(base+".records",std::ios::binary);f<<collision<<payload<<code<<payload;}
 auto make_index=[&](bool corrupt){
  std::ofstream f(base+".idx",std::ios::binary);f.write("HEPHIDX1",8);uint64_t count=2;f.write(reinterpret_cast<char*>(&count),8);
  const uint64_t size=code.size()+payload.size();
  const uint64_t entries[]={hash(code),2,0,size,hash(code),2,corrupt?uint64_t{1000000}:size,size};
  f.write(reinterpret_cast<const char*>(entries),sizeof(entries));
 };
 make_index(false);setenv("HEPHA_REGION_INDEX",base.c_str(),1);
 {
  IndexedCatalog catalog;const auto match=catalog.find(code);
  require(match!=catalog.end()&&match->second.size()==1&&match->second[0]["value"]==7);
  require(catalog.find(code)==match); // cached exact match
  require(catalog.find(collision)==catalog.end()); // forged fingerprint cannot bind a different bytecode
  require(catalog.find("ef")==catalog.end());
 }
 make_index(true);bool rejected=false;
 try{IndexedCatalog invalid;}catch(const std::runtime_error&){rejected=true;}
 require(rejected);std::filesystem::remove_all(path);
 std::cout<<"validated indexed catalog exact-code collision handling, caching, negative lookup and invalid ranges\n";
}
