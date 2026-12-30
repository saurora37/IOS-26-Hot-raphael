#include "a640_pm4.h"
#include "tri_a640_template.h"
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>
int main(){
  using namespace a640;
  const uint64_t PIVA=0x10000000ull;
  const uint64_t SCR=PIVA+0x1C20000ull;
  const uint32_t W=64,H=64,P=W*4,BYTES=P*H;
  GmemTriDesc d{};
  d.dst={PIVA+0x1D28000ull,BYTES,P};
  d.scratch_iova=SCR; d.width=W; d.height=H; d.gmem_offset=0x4000u;
  d.bin_w=W; d.bin_h=H; d.emit_rc3=true; d.full_bin=true; d.bin_lrz_feedback=2u;
  d.tri_template=kTriTemplate; d.tri_word_count=(uint32_t)(sizeof(kTriTemplate)/sizeof(kTriTemplate[0]));
  d.msaa_samples=4u; d.clear_before_draw=true; d.clear_rgba=0xFF000000u;
  auto v=build_gmem_tri_ib(d);
  std::string e;
  if(v.empty()||!validate_ib(v,e)){fprintf(stderr,"bad s19: %s\n",e.c_str()); return 1;}
  fprintf(stderr,"S19_N=%zu dwords (%zu bytes)\n",v.size(),v.size()*4);
  printf("static const uint32_t a640_gmem_s19_msaa4_ib[] = {\n");
  for(size_t i=0;i<v.size();i++){ if(i%8==0) printf("\t"); printf("0x%08xu,",v[i]); if(i%8==7||i+1==v.size()) printf("\n"); }
  printf("};\n");
  return 0;
}
