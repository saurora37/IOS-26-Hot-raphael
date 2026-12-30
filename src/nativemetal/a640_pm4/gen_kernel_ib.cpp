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
  auto mk_ls=[&](uint64_t soff,uint64_t doff,uint32_t goff){
    GmemLoadStoreDesc d{}; d.src={PIVA+soff,BYTES,P}; d.dst={PIVA+doff,BYTES,P};
    d.scratch_iova=SCR; d.width=W; d.height=H; d.gmem_offset=goff;
    return build_gmem_load_store_ib(d);
  };
  auto ls_reuse=mk_ls(0x1C00000ull,0x1C10000ull,0x4000u);
  auto ls_o0=mk_ls(0x1C40000ull,0x1C50000ull,0u);
  auto ls_o4000=mk_ls(0x1C60000ull,0x1C70000ull,0x4000u);
  GmemClearStoreDesc cd{}; cd.dst={PIVA+0x1C80000ull,BYTES,P}; cd.scratch_iova=SCR;
  cd.width=W; cd.height=H; cd.clear_rgba=0x55667788u; cd.gmem_offset=0x4000u;
  auto cs_o4000=build_gmem_clear_store_ib(cd);
  std::string e;
  auto ck=[&](const std::vector<uint32_t>&v,const char*n){ if(v.empty()||!validate_ib(v,e)){fprintf(stderr,"bad %s: %s\n",n,e.c_str()); return false;} return true; };
  if(!ck(ls_reuse,"ls_reuse")||!ck(ls_o0,"ls_o0")||!ck(ls_o4000,"ls_o4000")||!ck(cs_o4000,"cs_o4000")) return 1;
  printf("LS_REUSE_N=%zu LS_O0_N=%zu LS_O4000_N=%zu CS_O4000_N=%zu\n",
         ls_reuse.size(),ls_o0.size(),ls_o4000.size(),cs_o4000.size());
  auto emit=[&](const char*n,const std::vector<uint32_t>&v){
    printf("static const uint32_t %s[] = {\n",n);
    for(size_t i=0;i<v.size();i++){ if(i%8==0) printf("\t"); printf("0x%08xu,",v[i]); if(i%8==7||i+1==v.size()) printf("\n"); }
    printf("};\n");
  };
  emit("a640_gmem_load_store_ib",ls_reuse);
  emit("a640_gmem_ls_fresh_o0_ib",ls_o0);
  emit("a640_gmem_ls_fresh_o4000_ib",ls_o4000);
  emit("a640_gmem_clear_store_o4000_ib",cs_o4000);
  return 0;
}
