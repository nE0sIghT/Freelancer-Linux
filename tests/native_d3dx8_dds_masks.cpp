#include "d3dx8tex.h"
#include <array>
#include <cstdint>
#include <cstdio>
static void put(std::array<unsigned char,130>& d,unsigned off,uint32_t v) {
 for(unsigned i=0;i<4;++i)d[off+i]=v>>(8*i);
}
int main() {
 unsigned failures=0;
 for(unsigned variant=0;variant<2;++variant) {
  std::array<unsigned char,130> d{};d[0]='D';d[1]='D';d[2]='S';d[3]=' ';
  put(d,4,124);put(d,8,0x100f);put(d,12,1);put(d,16,1);put(d,20,2);
  put(d,76,32);put(d,80,0x41);put(d,88,16);put(d,108,0x1000);
  const uint32_t standard[]={0x0f00,0x00f0,0x000f,0xf000};
  const uint32_t rotated[]={0xf000,0x0f00,0x00f0,0x000f};
  for(unsigned i=0;i<4;++i)put(d,92+i*4,(variant?rotated:standard)[i]);
  d[128]=0x23;d[129]=0x81;
  D3DXIMAGE_INFO info{};
  const auto hr=D3DXGetImageInfoFromFileInMemory(d.data(),d.size(),&info);
  const bool ok=variant ? (hr<0 || info.Format!=D3DFMT_A4R4G4B4) :
      hr>=0 && info.Format==D3DFMT_A4R4G4B4 && info.Width==1 && info.Height==1;
  std::printf("%s %s HRESULT=%08x format=%u\n",ok?"OK":"FAIL",
   variant?"rotated masks must not masquerade as A4R4G4B4":"standard A4R4G4B4 accepted",unsigned(hr),unsigned(info.Format));
  failures+=!ok;
 }
 return failures?1:0;
}
