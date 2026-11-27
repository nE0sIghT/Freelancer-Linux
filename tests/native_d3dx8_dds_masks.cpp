#include "d3dx8tex.h"
#include <array>
#include <cstdint>
#include <cstdio>
template <std::size_t Size>
static void put(std::array<unsigned char,Size>& d,unsigned off,uint32_t v) {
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
 // X8R8G8B8 stores four bytes per pixel with the high byte unused.
 std::array<unsigned char, 132> opaque{};
 opaque[0] = 'D'; opaque[1] = 'D'; opaque[2] = 'S'; opaque[3] = ' ';
 put(opaque, 4, 124);
 put(opaque, 8, 0x100f);
 put(opaque, 12, 1);
 put(opaque, 16, 1);
 put(opaque, 20, 4);
 put(opaque, 76, 32);
 put(opaque, 80, 0x40);
 put(opaque, 88, 32);
 put(opaque, 92, 0x00ff0000);
 put(opaque, 96, 0x0000ff00);
 put(opaque, 100, 0x000000ff);
 put(opaque, 108, 0x1000);
 D3DXIMAGE_INFO info{};
 const auto hr = D3DXGetImageInfoFromFileInMemory(opaque.data(), opaque.size(), &info);
 const bool ok = hr >= 0 && info.Format == D3DFMT_X8R8G8B8 &&
                 info.Width == 1 && info.Height == 1;
 std::printf("%s standard X8R8G8B8 accepted\n", ok ? "OK" : "FAIL");
 failures += !ok;
 return failures?1:0;
}
