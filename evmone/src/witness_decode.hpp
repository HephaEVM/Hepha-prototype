#pragma once
#include <evmc/bytes.hpp>
#include <stdexcept>
#include <string_view>

namespace hepha::witness {
inline uint8_t digit(char c) {
 if(c>='0'&&c<='9')return uint8_t(c-'0');
 if(c>='a'&&c<='f')return uint8_t(c-'a'+10);
 if(c>='A'&&c<='F')return uint8_t(c-'A'+10);
 throw std::runtime_error("invalid hexadecimal witness");
}
// Fixture decoding and validation, shared by both methods. Allocate once and
// avoid a temporary string plus locale-aware integer parse for every byte.
inline evmc::bytes decode(std::string_view s) {
 if(s.starts_with("0x"))s.remove_prefix(2);
 evmc::bytes out((s.size()+1)/2,0);size_t i=0,j=0;
 if(s.size()%2)out[j++]=digit(s[i++]);
 while(i<s.size()){out[j++]=uint8_t((digit(s[i])<<4)|digit(s[i+1]));i+=2;}
 return out;
}
}
