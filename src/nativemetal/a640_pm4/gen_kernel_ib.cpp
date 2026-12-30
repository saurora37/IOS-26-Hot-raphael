#include "a640_pm4.h"
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>
int main(){
  using namespace a640;
  const uint64_t PIVA=0x10000000ull;
  const uint64_t SCR=PIVA+0x1C20000ull;
  const uint32_t W=64,H=64,P=W*4,BYTES=P*H;
  auto mk=[&](uint64_t soff,uint64_t doff,uint32_t goff,uint32_t bw,uint32_t bh,bool full,uint32_t lrz){
    GmemLoadStoreDesc d{}; d.src={PIVA+soff,BYTES,P}; d.dst={PIVA+doff,BYTES,P};
    d.scratch_iova=SCR; d.width=W; d.height=H; d.gmem_offset=goff;
    d.bin_w=bw; d.bin_h=bh; d.full_bin_size=full; d.bin_lrz_feedback=lrz;
    return build_gmem_load_store_ib(d);
  };
  // Stage 17: fixed SRC/DST pairs at 0x1D00000..0x1D1C000 (each 0x4000, no overlap with old slots <=0x1CD4000).
  auto s17_ctrl=mk(0x1D00000ull,0x1D04000ull,0x4000u,0u,0u,false,2u);
  auto s17_rc3 =mk(0x1D08000ull,0x1D0C000ull,0x4000u,64u,64u,false,2u);
  auto s17_full2=mk(0x1D10000ull,0x1D14000ull,0x4000u,64u,64u,true,2u);
  auto s17_full0=mk(0x1D18000ull,0x1D1C000ull,0x4000u,64u,64u,true,0u);
  std::string e;
  auto ck=[&](const std::vector<uint32_t>&v,const char*n){ if(v.empty()||!validate_ib(v,e)){fprintf(stderr,"bad %s: %s\n",n,e.c_str()); return false;} return true; };
  if(!ck(s17_ctrl,"s17_ctrl")||!ck(s17_rc3,"s17_rc3")||!ck(s17_full2,"s17_full2")||!ck(s17_full0,"s17_full0")) return 1;
  printf("S17_CTRL_N=%zu S17_RC3_N=%zu S17_FULL2_N=%zu S17_FULL0_N=%zu\n",
         s17_ctrl.size(),s17_rc3.size(),s17_full2.size(),s17_full0.size());
  auto emit=[&](const char*n,const std::vector<uint32_t>&v){
    printf("static const uint32_t %s[] = {\n",n);
    for(size_t i=0;i<v.size();i++){ if(i%8==0) printf("\t"); printf("0x%08xu,",v[i]); if(i%8==7||i+1==v.size()) printf("\n"); }
    printf("};\n");
  };
  emit("a640_gmem_s17_ctrl_bin0_ib",s17_ctrl);
  emit("a640_gmem_s17_rc3_64_ib",s17_rc3);
  emit("a640_gmem_s17_full64_lrz2_ib",s17_full2);
  emit("a640_gmem_s17_full64_lrz0_ib",s17_full0);
  return 0;
}
