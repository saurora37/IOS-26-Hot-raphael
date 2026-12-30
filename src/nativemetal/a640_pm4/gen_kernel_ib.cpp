#include "a640_pm4.h"
#include <cstdio>
#include <cstdint>
#include <vector>
int main(){
  using namespace a640;
  const uint64_t SRC=0x10000000ull+0x1C00000ull, DST=0x10000000ull+0x1C10000ull, SCR=0x10000000ull+0x1C20000ull;
  const uint32_t W=64,H=64,P=W*4;
  BlitDesc bd{}; bd.src={SRC,P*H,P}; bd.dst={DST,P*H,P}; bd.scratch_iova=SCR; bd.src_w=W; bd.src_h=H; bd.dst_w=W; bd.dst_h=H;
  auto ci=build_copy_ib(bd);
  ClearDesc cd{}; cd.dst={DST,P*H,P}; cd.scratch_iova=SCR; cd.width=W; cd.height=H; cd.rgba=0xFF0000FFu;
  auto cl=build_clear_ib(cd);
  std::string e; if(!validate_ib(ci,e)||!validate_ib(cl,e)){fprintf(stderr,"bad %s\n",e.c_str());return 1;}
  GmemClearStoreDesc gd{}; gd.dst={DST,P*H,P}; gd.scratch_iova=SCR; gd.width=W; gd.height=H; gd.clear_rgba=0x44332211u;
  auto gm=build_gmem_clear_store_ib(gd);
  if(gm.empty()||!validate_ib(gm,e)){fprintf(stderr,"bad gmem %s\n",e.c_str());return 1;}
  printf("SRC=0x%llx DST=0x%llx SCR=0x%llx COPY_N=%zu CLEAR_N=%zu GMEM_N=%zu\n",(unsigned long long)SRC,(unsigned long long)DST,(unsigned long long)SCR,ci.size(),cl.size(),gm.size());
  for(int k=0;k<3;k++){auto &v=k==0?ci:(k==1?cl:gm); printf("static const uint32_t a640_%s[] = {\n",k==0?"smoke_copy":(k==1?"smoke_clear":"gmem_clear_store_ib"));
    for(size_t i=0;i<v.size();i++){ if(i%8==0) printf("\t"); printf("0x%08xu,",v[i]); if(i%8==7||i+1==v.size()) printf("\n"); }
    printf("};\n");}
  return 0;
}
