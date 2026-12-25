/* ACABFP: ABF-to-native Merlin i386 ahead-of-time compiler. */
#define main fbc_reference_main
#include "../flvm/flvm.c"
#undef main
#define ABF_RUNTIME_EMBED
#include "abfrt.c"
#undef ABF_RUNTIME_EMBED
#ifdef MERLINOS
#include "merlin.h"
#endif

typedef struct { unsigned char *p; size_t n,cap; } Code;
typedef struct { size_t at; unsigned kind,id,add; } Reloc;
typedef struct { size_t at; size_t target; unsigned width; } Branch;
typedef struct { size_t code_off,code_len; } NativeFunction;
typedef struct {
    Code code,data;
    Reloc *rel;size_t nr,cr;
    Branch *br;size_t nb,cb;
    unsigned *str_off;
    NativeFunction *fn;
} Native;
enum { REL_FUNC=1, REL_PRINT=2, REL_STRING=3, REL_GLOBAL=4, REL_BOUND=5, REL_DIVMOD=6 };
static int32_t disp(unsigned slot,unsigned high);
static int frame_load(Code *c,unsigned reg,unsigned slot,unsigned high);
static int frame_store(Code *c,unsigned reg,unsigned slot,unsigned high);
static int emit_mov_imm(Code *c,unsigned reg,uint32_t x);
static int zero_high(Code *c,unsigned slot);

static int code_need(Code *c,size_t n)
{ if(n>SIZE_MAX-c->n)return 0;size_t need=c->n+n;if(need<=c->cap)return 1;size_t cap=c->cap?c->cap:512;while(cap<need){if(cap>SIZE_MAX/2){cap=need;break;}cap*=2;}unsigned char *p=(unsigned char*)realloc(c->p,cap);if(!p)return 0;c->p=p;c->cap=cap;return 1; }
static int emit(Code *c,const void *p,size_t n){if(!code_need(c,n))return 0;if(n)memcpy(c->p+c->n,p,n);c->n+=n;return 1;}
static int e8(Code *c,unsigned x){unsigned char q=(unsigned char)x;return emit(c,&q,1);}
static int e32(Code *c,uint32_t x){unsigned char q[4];abf_wr32(q,x);return emit(c,q,4);}
static int add_reloc(Native *n,size_t at,unsigned kind,unsigned id,unsigned add)
{if(n->nr==n->cr){size_t nc=n->cr?n->cr*2:32;Reloc *p=(Reloc*)realloc(n->rel,nc*sizeof *p);if(!p)return 0;n->rel=p;n->cr=nc;}n->rel[n->nr++]=(Reloc){at,kind,id,add};return 1;}
static int add_branch(Native *n,size_t at,size_t target,unsigned width)
{if(n->nb==n->cb){size_t nc=n->cb?n->cb*2:32;Branch *p=(Branch*)realloc(n->br,nc*sizeof *p);if(!p)return 0;n->br=p;n->cb=nc;}n->br[n->nb++]=(Branch){at,target,width};return 1;}
static int emit_local_jcc(Code *c,unsigned cc,size_t *field)
{if(!e8(c,0x0f)||!e8(c,cc))return 0;*field=c->n;return e32(c,0);}
static int emit_local_jmp(Code *c,size_t *field)
{if(!e8(c,0xe9))return 0;*field=c->n;return e32(c,0);}
static int patch_local_branch(Code *c,size_t field,size_t target)
{if(field>c->n||c->n-field<4)return 0;int64_t d=(int64_t)target-(int64_t)(field+4);if(d<INT32_MIN||d>INT32_MAX)return 0;abf_wr32(c->p+field,(uint32_t)(int32_t)d);return 1;}
static int emit_native_abort(Code *c)
{const unsigned char p[]={0xb8,0x02,0,0,0,0xbb,0x01,0,0,0,0xcd,0x80,0x0f,0x0b};return emit(c,p,sizeof p);}
static int emit_bound_fld(Native *n,unsigned id)
{if(id>=4||!e8(&n->code,0xdd)||!e8(&n->code,0x05))return 0;size_t at=n->code.n;if(!e32(&n->code,0))return 0;return add_reloc(n,at,REL_BOUND,id,0);}
static int emit_float_load(Code *c,unsigned is64,unsigned slot)
{return e8(c,is64?0xdd:0xd9)&&e8(c,0x85)&&e32(c,(uint32_t)disp(slot,0));}
static int emit_float_store(Code *c,unsigned is64,unsigned slot)
{return e8(c,is64?0xdd:0xd9)&&e8(c,0x9d)&&e32(c,(uint32_t)disp(slot,0));}
static int emit_float_cast(Native *n,unsigned op,unsigned slot)
{
    Code *c=&n->code;unsigned src64=op==FBC_F64_TO_F32||op==FBC_F64_TO_I32||op==FBC_F64_TO_I64;
    unsigned dst64=op==FBC_I32_TO_F64||op==FBC_I64_TO_F64||op==FBC_F32_TO_F64;
    if(op==FBC_I32_TO_F32||op==FBC_I32_TO_F64||op==FBC_I64_TO_F32||op==FBC_I64_TO_F64){
        unsigned src64int=op==FBC_I64_TO_F32||op==FBC_I64_TO_F64;
        if(!e8(c,src64int?0xdf:0xdb)||!e8(c,0x85)||!e32(c,(uint32_t)disp(slot,0))||!emit_float_store(c,dst64,slot))return 0;
        if(!dst64&&!zero_high(c,slot))return 0;return 1;
    }
    if(op==FBC_F32_TO_F64||op==FBC_F64_TO_F32){
        if(!emit_float_load(c,src64,slot)||!emit_float_store(c,dst64,slot))return 0;
        if(!dst64&&!zero_high(c,slot))return 0;return 1;
    }
    if(op==FBC_F32_TO_I32||op==FBC_F64_TO_I32||op==FBC_F32_TO_I64||op==FBC_F64_TO_I64){
        unsigned dst_i64=op==FBC_F32_TO_I64||op==FBC_F64_TO_I64;size_t invalid[4],done_jump;unsigned ni=0;
        if(!emit_bound_fld(n,dst_i64?2:0)||!emit_float_load(c,src64,slot)||!emit(c,"\xdf\xf1\xdd\xd8",4)||!emit_local_jcc(c,0x82,&invalid[ni++])||!emit_local_jcc(c,0x8a,&invalid[ni++]))return 0;
        if(!emit_bound_fld(n,dst_i64?3:1)||!emit_float_load(c,src64,slot)||!emit(c,"\xdf\xf1\xdd\xd8",4)||!emit_local_jcc(c,dst_i64?0x83:0x87,&invalid[ni++])||!emit_local_jcc(c,0x8a,&invalid[ni++]))return 0;
        if(!e8(c,dst_i64?0xdf:0xdb)||!e8(c,0x8d)||!e32(c,(uint32_t)disp(slot,0))||(!dst_i64&&!zero_high(c,slot))||!emit_local_jmp(c,&done_jump))return 0;
        size_t trap=c->n;if(!emit_native_abort(c))return 0;size_t done=c->n;
        for(unsigned i=0;i<ni;i++)if(!patch_local_branch(c,invalid[i],trap))return 0;
        return patch_local_branch(c,done_jump,done);
    }
    return 0;
}
static int emit_i64_compare(Code *c,unsigned op,unsigned left,unsigned right)
{
    if(!frame_load(c,2,left,4)||!frame_load(c,1,right,4)||!emit(c,"\x39\xca",2))return 0;
    size_t yes[2],no[2],jy=0,jn=0;
    if(op==FBC_I64_EQ){if(!emit_local_jcc(c,0x85,&no[jn++]))return 0;}
    else if(op==FBC_I64_NE){if(!emit_local_jcc(c,0x85,&yes[jy++]))return 0;}
    else if(op==FBC_I64_LT||op==FBC_I64_LE){if(!emit_local_jcc(c,0x8c,&yes[jy++])||!emit_local_jcc(c,0x8f,&no[jn++]))return 0;}
    else if(op==FBC_I64_GT||op==FBC_I64_GE){if(!emit_local_jcc(c,0x8f,&yes[jy++])||!emit_local_jcc(c,0x8c,&no[jn++]))return 0;}
    else return 0;
    if(!frame_load(c,0,left,0)||!frame_load(c,3,right,0)||!emit(c,"\x39\xd8",2))return 0;
    unsigned lowcc=op==FBC_I64_EQ?0x84:op==FBC_I64_NE?0x85:op==FBC_I64_LT?0x82:op==FBC_I64_LE?0x86:op==FBC_I64_GT?0x87:0x83;
    if(!emit_local_jcc(c,lowcc,&yes[jy++])||!emit_local_jmp(c,&no[jn++]))return 0;
    size_t no_at=c->n;if(!emit(c,"\x31\xc0",2))return 0;size_t done_jump;if(!emit_local_jmp(c,&done_jump))return 0;
    size_t yes_at=c->n;if(!emit_mov_imm(c,0,1))return 0;size_t done_at=c->n;
    for(size_t i=0;i<jy;i++)if(!patch_local_branch(c,yes[i],yes_at))return 0;
    for(size_t i=0;i<jn;i++)if(!patch_local_branch(c,no[i],no_at))return 0;
    return patch_local_branch(c,done_jump,done_at);
}
static int append_i64_divmod_helper(Native *n,size_t *helper_off)
{
    Code *c=&n->code;*helper_off=c->n;
    if(!emit(c,"\x55\x89\xe5\x53\x56\x57\x83\xec\x2c",9))return 0;
    if(!emit(c,"\x8b\x45\x08\x89\x45\xf0\x8b\x45\x0c\x89\x45\xec\x8b\x45\x10\x89\x45\xe8\x8b\x45\x14\x89\x45\xe4",24))return 0;
    if(!emit(c,"\x8b\x45\x10\x0b\x45\x14\x85\xc0",8))return 0;size_t zero_divisor;
    if(!emit_local_jcc(c,0x84,&zero_divisor))return 0;
    if(!emit(c,"\x8b\x45\xec\xc1\xe8\x1f\x89\x45\xc8\x8b\x45\xe4\xc1\xe8\x1f\x33\x45\xc8\x89\x45\xcc",21))return 0;
    size_t skip_a,skip_b;
    if(!emit(c,"\x83\x7d\xc8\x00",4)||!emit_local_jcc(c,0x84,&skip_a)||!emit(c,"\xf7\x5d\xf0\x83\x55\xec\x00\xf7\x5d\xec",10))return 0;
    if(!patch_local_branch(c,skip_a,c->n)||!emit(c,"\xf7\x45\xe4\x00\x00\x00\x80",7)||!emit_local_jcc(c,0x84,&skip_b)||!emit(c,"\xf7\x5d\xe8\x83\x55\xe4\x00\xf7\x5d\xe4",10)||!patch_local_branch(c,skip_b,c->n))return 0;
    if(!emit(c,"\xc7\x45\xe0\x00\x00\x00\x00\xc7\x45\xdc\x00\x00\x00\x00\xc7\x45\xd8\x00\x00\x00\x00\xc7\x45\xd4\x00\x00\x00\x00\xc7\x45\xd0\x40\x00\x00\x00",35))return 0;
    size_t loop=c->n;
    if(!emit(c,"\xc1\x65\xf0\x01\xc1\x55\xec\x01\xc1\x55\xd8\x01\xc1\x55\xd4\x01\xc1\x65\xe0\x01\xc1\x55\xdc\x01",24))return 0;
    if(!emit(c,"\x8b\x45\xd4\x3b\x45\xe4",6))return 0;size_t subtract_hi,skip_sub,subtract_lo;
    if(!emit_local_jcc(c,0x87,&subtract_hi)||!emit_local_jcc(c,0x82,&skip_sub)||!emit(c,"\x8b\x45\xd8\x3b\x45\xe8",6)||!emit_local_jcc(c,0x83,&subtract_lo)||!emit_local_jmp(c,&skip_sub))return 0;
    size_t subtract_at=c->n;
    if(!emit(c,"\x8b\x45\xd8\x2b\x45\xe8\x89\x45\xd8\x8b\x45\xd4\x1b\x45\xe4\x89\x45\xd4\x83\x4d\xe0\x01",22))return 0;
    size_t next=c->n;if(!patch_local_branch(c,subtract_hi,subtract_at)||!patch_local_branch(c,subtract_lo,subtract_at)||!patch_local_branch(c,skip_sub,next))return 0;
    if(!emit(c,"\x83\x6d\xd0\x01",4))return 0;size_t loop_again;if(!emit_local_jcc(c,0x85,&loop_again)||!patch_local_branch(c,loop_again,loop))return 0;
    size_t no_qsign,no_rsign;
    if(!emit(c,"\x83\x7d\xcc\x00",4)||!emit_local_jcc(c,0x84,&no_qsign)||!emit(c,"\xf7\x5d\xe0\x83\x55\xdc\x00\xf7\x5d\xdc",10)||!patch_local_branch(c,no_qsign,c->n))return 0;
    if(!emit(c,"\x83\x7d\xc8\x00",4)||!emit_local_jcc(c,0x84,&no_rsign)||!emit(c,"\xf7\x5d\xd8\x83\x55\xd4\x00\xf7\x5d\xd4",10)||!patch_local_branch(c,no_rsign,c->n))return 0;
    size_t choose_r,done;
    if(!emit(c,"\x83\x7d\x18\x00",4)||!emit_local_jcc(c,0x85,&choose_r)||!emit(c,"\x8b\x45\xe0\x8b\x55\xdc",6)||!emit_local_jmp(c,&done))return 0;
    size_t r_at=c->n;if(!emit(c,"\x8b\x45\xd8\x8b\x55\xd4",6))return 0;size_t epilogue=c->n;
    if(!patch_local_branch(c,choose_r,r_at)||!patch_local_branch(c,done,epilogue)||!emit(c,"\x83\xc4\x2c\x5f\x5e\x5b\x5d\xc3",8))return 0;
    size_t abort_at=c->n;if(!emit_native_abort(c))return 0;return patch_local_branch(c,zero_divisor,abort_at);
}
static int native_reloc_imm(Native *n,unsigned kind,unsigned id,unsigned add)
{size_t at=n->code.n;if(!e32(&n->code,0))return 0;return add_reloc(n,at,kind,id,add);}
static int32_t disp(unsigned slot,unsigned high)
{uint64_t off=((uint64_t)slot+1u)*8u-high;if(off>INT32_MAX)return INT32_MIN;return -(int32_t)off;}
static int mov_load(Code *c,unsigned reg,int32_t d)
{unsigned char op[2]={0x8b,0x85};if(reg==3){op[1]=0x9d;}else if(reg==1){op[1]=0x8d;}else if(reg==2){op[1]=0x95;}else if(reg!=0)return 0;return emit(c,op,2)&&e32(c,(uint32_t)d);}
static int mov_store(Code *c,unsigned reg,int32_t d)
{unsigned char op[2]={0x89,0x85};if(reg==3){op[1]=0x9d;}else if(reg==1){op[1]=0x8d;}else if(reg==2){op[1]=0x95;}else if(reg!=0)return 0;return emit(c,op,2)&&e32(c,(uint32_t)d);}
static int frame_load(Code *c,unsigned reg,unsigned slot,unsigned high)
{int32_t d=disp(slot,high);return d!=INT32_MIN&&mov_load(c,reg,d);}
static int frame_store(Code *c,unsigned reg,unsigned slot,unsigned high)
{int32_t d=disp(slot,high);return d!=INT32_MIN&&mov_store(c,reg,d);}
static int emit_mov_imm(Code *c,unsigned reg,uint32_t x)
{unsigned char op=(unsigned char)(0xb8+reg);return e8(c,op)&&e32(c,x);}
static int zero_high(Code *c,unsigned slot){return emit_mov_imm(c,0,0)&&frame_store(c,0,slot,4);}
static int native_push_value(Code *c,unsigned slot)
{return frame_load(c,2,slot,4)&&e8(c,0x52)&&frame_load(c,0,slot,0)&&e8(c,0x50);}
static int add_branch_placeholder(Native *n,unsigned condition,size_t target)
{
    size_t at=n->code.n;if(condition==0){if(!e8(&n->code,0xe9))return 0;at=n->code.n;if(!e32(&n->code,0))return 0;return add_branch(n,at,target,4);}
    if(!e8(&n->code,0x0f)||!e8(&n->code,(unsigned)(condition==1?0x84:0x85)))return 0;at=n->code.n;if(!e32(&n->code,0))return 0;return add_branch(n,at,target,4);
}
static unsigned stack_effect(VM *v,Function *f,size_t pc,unsigned *pop,unsigned *push)
{
    unsigned op=v->sec[6].p[pc];*pop=*push=0;
    if(op==FBC_PUSH_CONST||op==FBC_PUSH_NULL||op==FBC_LOAD_LOCAL||op==FBC_LOAD_GLOBAL)*push=1;
    else if(op==FBC_STORE_LOCAL||op==FBC_STORE_GLOBAL||op==FBC_POP||op==FBC_JMP_IF_FALSE||op==FBC_JMP_IF_TRUE||op==FBC_RET)*pop=1;
    else if(op==FBC_DUP)*pop=1,*push=2;
    else if(is_binary(op)||op==FBC_ARRAY_GET)*pop=2,*push=1;
    else if(op==FBC_ARRAY_SET)*pop=3;
    else if(op==FBC_FIELD_GET)*pop=1,*push=1;
    else if(op==FBC_FIELD_SET)*pop=2;
    else if(op==FBC_NEW_ARRAY)*pop=rd16(v->sec[6].p+pc+5),*push=1;
    else if(op==FBC_NEW_STRUCT)*push=1;
    else if(op==FBC_CALL){unsigned id=rd32(v->sec[6].p+pc+1);*pop=v->funcs[id].argc;*push=type_kind(v,v->funcs[id].result)!=FBC_T_VOID;}
    else if(op==FBC_CALL_IMPORT){unsigned id=rd32(v->sec[6].p+pc+1);*pop=v->imports[id].argc;*push=type_kind(v,v->imports[id].result)!=FBC_T_VOID;}
    else if(op==FBC_STR_LEN||op==FBC_ARRAY_LEN)*pop=1,*push=1;
    else if(op==FBC_RET_VOID||op==FBC_JMP||op==FBC_NOP||op==FBC_TRAP){}
    else if((op>=FBC_I32_NEG&&op<=FBC_I32_GE)||(op>=FBC_I64_NEG&&op<=FBC_I64_GE)||
            (op>=FBC_F32_NEG&&op<=FBC_F64_GE)||(op>=FBC_I32_TO_I64&&op<=FBC_F64_TO_I32)||
            (op>=FBC_I32_AND&&op<=FBC_I32_SHR)||(op>=FBC_I64_AND&&op<=FBC_I64_SHR)||
            (op>=FBC_I64_TO_F32&&op<=FBC_BOOLIFY))*pop=1,*push=1;
    else return 0;(void)f;return 1;
}
static int compute_depth(VM *v,unsigned fi,int **out,unsigned **map_out)
{
    Function *f=&v->funcs[fi];size_t len=f->len,start=f->off,end=start+len;int *depth=(int*)malloc((len+1)*sizeof(int));unsigned *map=(unsigned*)malloc((len+1)*sizeof(unsigned));unsigned char *boundary=(unsigned char*)calloc(len+1,1);size_t *queue=(size_t*)malloc((len+1)*sizeof(size_t));if(!depth||!map||!boundary||!queue){free(depth);free(map);free(boundary);free(queue);return 0;}for(size_t i=0;i<=len;i++){depth[i]=-1;map[i]=UINT_MAX;}size_t p=start;unsigned idx=0;while(p<end){unsigned n=insn_len(v->sec[6].p[p]);if(!n||n>end-p)goto bad;boundary[p-start]=1;map[p-start]=idx++;p+=n;}if(p!=end)goto bad;map[len]=idx;boundary[len]=1;size_t qh=0,qt=0;depth[0]=0;queue[qt++]=start;
    while(qh<qt){p=queue[qh++];unsigned op=v->sec[6].p[p],n=insn_len(op),pop,push;if(!stack_effect(v,f,p,&pop,&push))goto bad;int d=depth[p-start];if(d<(int)pop)goto bad;int next=d-(int)pop+(int)push;if(next>f->max_stack||next>65535)goto bad;size_t succ[2];unsigned ns=0;if(op==FBC_JMP||op==FBC_JMP_IF_FALSE||op==FBC_JMP_IF_TRUE){int32_t rel=(int32_t)rd32(v->sec[6].p+p+1);int64_t dst=(int64_t)p+5+rel;if(dst<(int64_t)start||dst>=(int64_t)end||!boundary[(size_t)dst-start])goto bad;succ[ns++]=(size_t)dst;if(op!=FBC_JMP&&p+n<end)succ[ns++]=p+n;}else if(op!=FBC_RET&&op!=FBC_RET_VOID&&op!=FBC_TRAP&&p+n<end)succ[ns++]=p+n;for(unsigned i=0;i<ns;i++){size_t r=succ[i]-start;if(depth[r]<0){depth[r]=next;queue[qt++]=succ[i];}else if(depth[r]!=next)goto bad;}}
    free(boundary);free(queue);*out=depth;*map_out=map;return 1;
bad:free(depth);free(map);free(boundary);free(queue);return 0;
}
static int emit_call_reloc(Native *n,unsigned kind,unsigned id)
{if(!e8(&n->code,0xe8))return 0;size_t at=n->code.n;if(!e32(&n->code,0))return 0;return add_reloc(n,at,kind,id,0);}
static int compile_function(Native *n,VM *v,unsigned fi)
{
    Function *f=&v->funcs[fi];int *depth=NULL;unsigned *map=NULL;if(!compute_depth(v,fi,&depth,&map))return 0;
    n->fn[fi].code_off=n->code.n;size_t first_branch=n->nb;unsigned total=f->argc+f->nlocals;uint64_t frame64=((uint64_t)total+f->max_stack+4u)*8u;if(frame64>1024u*1024u){free(depth);free(map);return 0;}unsigned frame=(unsigned)frame64,scratch=total+f->max_stack;
    if(!e8(&n->code,0x55)||!emit(&n->code,"\x89\xe5",2))goto bad;
    if(frame){if(!emit(&n->code,"\x81\xec",2)||!e32(&n->code,frame))goto bad;}
    for(unsigned i=0;i<f->argc;i++){int32_t low=(int32_t)(8+i*8),high=low+4;if(!emit(&n->code,"\x8b\x85",2)||!e32(&n->code,(uint32_t)low)||!frame_store(&n->code,0,i,0)||!emit(&n->code,"\x8b\x85",2)||!e32(&n->code,(uint32_t)high)||!frame_store(&n->code,0,i,4))goto bad;}
    const unsigned char *code=v->sec[6].p;size_t end=(size_t)f->off+f->len,last_pc=f->off;unsigned last_op=0;
    for(size_t pc=f->off;pc<end;){unsigned op=code[pc],len=insn_len(op),pop=0,push=0;last_pc=pc;last_op=op;size_t native_start=n->code.n;map[pc-f->off]=(unsigned)(native_start-n->fn[fi].code_off);if(depth[pc-f->off]<0){if(!e8(&n->code,0x90))goto bad;pc+=len;continue;}unsigned d=(unsigned)depth[pc-f->off];if(!stack_effect(v,f,pc,&pop,&push)){fprintf(stderr,"ACABFP: no stack model for opcode 0x%02x\n",op);goto bad;}unsigned s=total+d-pop;
        if(op==FBC_NOP||op==FBC_POP){}
        else if(op==FBC_PUSH_CONST){unsigned id=rd32(code+pc+1);Constant *c=&v->constants[id];unsigned slot=total+d;if(c->kind==6){unsigned sid=rd32(c->data);if(!emit_mov_imm(&n->code,0,0)||!add_reloc(n,n->code.n-4,REL_STRING,sid,0)||!frame_store(&n->code,0,slot,0)||!zero_high(&n->code,slot))goto bad;}else{uint64_t bits=0;if(c->len)memcpy(&bits,c->data,c->len);if(!emit_mov_imm(&n->code,0,(uint32_t)bits)||!frame_store(&n->code,0,slot,0)||!emit_mov_imm(&n->code,0,(uint32_t)(bits>>32))||!frame_store(&n->code,0,slot,4))goto bad;}}
        else if(op==FBC_PUSH_NULL){if(!emit_mov_imm(&n->code,0,0)||!frame_store(&n->code,0,total+d,0)||!frame_store(&n->code,0,total+d,4))goto bad;}
        else if(op==FBC_LOAD_LOCAL){unsigned local=rd16(code+pc+1);if(!frame_load(&n->code,0,local,0)||!frame_store(&n->code,0,total+d,0)||!frame_load(&n->code,0,local,4)||!frame_store(&n->code,0,total+d,4))goto bad;}
        else if(op==FBC_STORE_LOCAL){unsigned local=rd16(code+pc+1);if(!frame_load(&n->code,0,total+d-1,0)||!frame_store(&n->code,0,local,0)||!frame_load(&n->code,0,total+d-1,4)||!frame_store(&n->code,0,local,4))goto bad;}
        else if(op==FBC_DUP){if(!frame_load(&n->code,0,total+d-1,0)||!frame_store(&n->code,0,total+d,0)||!frame_load(&n->code,0,total+d-1,4)||!frame_store(&n->code,0,total+d,4))goto bad;}
        else if(op==FBC_LOAD_GLOBAL){unsigned gid=rd32(code+pc+1);if(!e8(&n->code,0xb8)||!native_reloc_imm(n,REL_GLOBAL,gid,0)||!emit(&n->code,"\x8b\x08",2)||!frame_store(&n->code,1,total+d,0)||!emit(&n->code,"\x8b\x50\x04",3)||!frame_store(&n->code,2,total+d,4))goto bad;}
        else if(op==FBC_STORE_GLOBAL){unsigned gid=rd32(code+pc+1);if(!frame_load(&n->code,0,total+d-1,0)||!e8(&n->code,0xbb)||!native_reloc_imm(n,REL_GLOBAL,gid,0)||!emit(&n->code,"\x89\x03",2)||!frame_load(&n->code,2,total+d-1,4)||!emit(&n->code,"\x89\x53\x04",3))goto bad;}
        else if(op==FBC_JMP||op==FBC_JMP_IF_FALSE||op==FBC_JMP_IF_TRUE){int32_t rel=(int32_t)rd32(code+pc+1);size_t target=(size_t)((int64_t)(pc-f->off)+5+rel);if(op!=FBC_JMP){if(!frame_load(&n->code,0,total+d-1,0)||!emit(&n->code,"\x0b\x85",2)||!e32(&n->code,(uint32_t)disp(total+d-1,4))||!emit(&n->code,"\x85\xc0",2))goto bad;}if(!add_branch_placeholder(n,op==FBC_JMP?0:(op==FBC_JMP_IF_FALSE?1:2),target))goto bad;}
        else if(op==FBC_CALL){unsigned id=rd32(code+pc+1),argc=code[pc+5];for(unsigned j=argc;j>0;j--)if(!native_push_value(&n->code,total+d-argc+j-1))goto bad;if(!emit_call_reloc(n,REL_FUNC,id))goto bad;if(argc&&!emit(&n->code,"\x81\xc4",2))goto bad;if(argc&&!e32(&n->code,argc*8))goto bad;if(type_kind(v,v->funcs[id].result)!=FBC_T_VOID){if(!frame_store(&n->code,0,s,0)||!frame_store(&n->code,2,s,4))goto bad;}}
        else if(op==FBC_CALL_IMPORT){unsigned id=rd32(code+pc+1),argc=code[pc+5];const char *name=vstr(v,v->imports[id].name);int print_name=!strcmp(name,"std.print")||!strcmp(name,"__print")||!strcmp(name,"print")||!strcmp(name,"print_var");if(argc!=1||!print_name||v->imports[id].argc!=1||type_kind(v,v->imports[id].args[0])!=FBC_T_STR){fprintf(stderr,"ACABFP: native backend cannot lower import '%s' with this signature\n",name);goto bad;}if(!native_push_value(&n->code,total+d-1)||!emit_call_reloc(n,REL_PRINT,0))goto bad;if(!emit(&n->code,"\x81\xc4\x08\x00\x00\x00",6))goto bad;}
        else if(op==FBC_RET){if(!frame_load(&n->code,0,total+d-1,0)||!frame_load(&n->code,2,total+d-1,4)||!emit(&n->code,"\xc9\xc3",2))goto bad;}
        else if(op==FBC_RET_VOID){if(!emit(&n->code,"\x31\xc0\x31\xd2\xc9\xc3",6))goto bad;}
        else if(op==FBC_TRAP){if(!emit_mov_imm(&n->code,0,2)||!emit_mov_imm(&n->code,3,1)||!emit(&n->code,"\xcd\x80\xf4",3))goto bad;}
        else if(op>=FBC_I32_ADD&&op<=FBC_I32_GE){unsigned l=s,r=s+1;if(!frame_load(&n->code,0,l,0)||!frame_load(&n->code,3,r,0))goto bad;
            if(op==FBC_I32_ADD){if(!emit(&n->code,"\x01\xd8",2))goto bad;}
            else if(op==FBC_I32_SUB){if(!emit(&n->code,"\x29\xd8",2))goto bad;}
            else if(op==FBC_I32_MUL){if(!emit(&n->code,"\x0f\xaf\xc3",3))goto bad;}
            else if(op==FBC_I32_DIV||op==FBC_I32_MOD){
                size_t nonzero,normal,done;
                if(!emit(&n->code,"\x85\xdb",2)||!emit_local_jcc(&n->code,0x85,&nonzero)||!emit_native_abort(&n->code))goto bad;
                if(!emit(&n->code,"\x3d\x00\x00\x00\x80",5)||!emit_local_jcc(&n->code,0x85,&normal)||!emit(&n->code,"\x83\xfb\xff",3)||!emit_local_jcc(&n->code,0x85,&normal))goto bad;
                if(op==FBC_I32_DIV){if(!emit_mov_imm(&n->code,0,0x80000000u))goto bad;}else if(!emit_mov_imm(&n->code,0,0))goto bad;
                if(!emit_local_jmp(&n->code,&done))goto bad;
                size_t normal_at=n->code.n;
                if(!emit(&n->code,"\x99\xf7\xfb",3))goto bad;
                if(op==FBC_I32_MOD&&!emit(&n->code,"\x89\xd0",2))goto bad;
                size_t done_at=n->code.n;
                if(!patch_local_branch(&n->code,nonzero,normal_at)||!patch_local_branch(&n->code,normal,normal_at)||!patch_local_branch(&n->code,done,done_at))goto bad;
            }
            else {unsigned char cc=op==FBC_I32_EQ?0x94:op==FBC_I32_NE?0x95:op==FBC_I32_LT?0x9c:op==FBC_I32_LE?0x9e:op==FBC_I32_GT?0x9f:0x9d;if(!emit(&n->code,"\x39\xd8\x0f",3)||!e8(&n->code,cc)||!e8(&n->code,0xc0)||!emit(&n->code,"\x0f\xb6\xc0",3))goto bad;}
            if(!frame_store(&n->code,0,l,0)||!zero_high(&n->code,l))goto bad;}
        else if(op>=FBC_I32_AND&&op<=FBC_I32_SHR){unsigned l=s,r=s+1;if(!frame_load(&n->code,0,l,0)||!frame_load(&n->code,3,r,0))goto bad;
            if(op==FBC_I32_AND){if(!emit(&n->code,"\x21\xd8",2))goto bad;}
            else if(op==FBC_I32_OR){if(!emit(&n->code,"\x09\xd8",2))goto bad;}
            else if(op==FBC_I32_XOR){if(!emit(&n->code,"\x31\xd8",2))goto bad;}
            else{size_t valid;if(!emit(&n->code,"\x83\xfb\x1f",3)||!emit_local_jcc(&n->code,0x86,&valid)||!emit_native_abort(&n->code)||!e8(&n->code,0x89)||!e8(&n->code,0xd9)||!emit(&n->code,op==FBC_I32_SHL?"\xd3\xe0":"\xd3\xf8",2)||!patch_local_branch(&n->code,valid,n->code.n))goto bad;}
            if(!frame_store(&n->code,0,l,0)||!zero_high(&n->code,l))goto bad;}
        else if((op>=FBC_F32_ADD&&op<=FBC_F32_GE)||(op>=FBC_F64_ADD&&op<=FBC_F64_GE)){unsigned is64=op>=FBC_F64_ADD,l=s,r=s+1;unsigned rel=op-(is64?FBC_F64_ADD:FBC_F32_ADD);if(rel==4)goto bad;if(rel<=3){const unsigned char modrm[]={0x85,0xa5,0x8d,0xb5};if(!emit_float_load(&n->code,is64,l)||!e8(&n->code,is64?0xdc:0xd8)||!e8(&n->code,modrm[rel])||!e32(&n->code,(uint32_t)disp(r,0))||!emit_float_store(&n->code,is64,l)||(!is64&&!zero_high(&n->code,l)))goto bad;}else{unsigned setcc=rel==5?0x94:rel==6?0x95:rel==7?0x92:rel==8?0x96:rel==9?0x97:0x93;if(!emit_float_load(&n->code,is64,r)||!emit_float_load(&n->code,is64,l)||!emit(&n->code,"\xdf\xf1\xdd\xd8",4)||!e8(&n->code,0x0f)||!e8(&n->code,setcc)||!e8(&n->code,0xc0)||!e8(&n->code,0x0f)||!e8(&n->code,rel==6?0x9a:0x9b)||!e8(&n->code,0xc3)||!emit(&n->code,rel==6?"\x08\xd8":"\x20\xd8",2)||!emit(&n->code,"\x0f\xb6\xc0",3)||!frame_store(&n->code,0,l,0)||!zero_high(&n->code,l))goto bad;}}
        else if(op==FBC_F32_NEG||op==FBC_F64_NEG){unsigned slot=total+d-1,is64=op==FBC_F64_NEG;if(!emit_float_load(&n->code,is64,slot)||!emit(&n->code,"\xd9\xe0",2)||!emit_float_store(&n->code,is64,slot)||(!is64&&!zero_high(&n->code,slot)))goto bad;}
        else if(op==FBC_I32_NEG||op==FBC_BIT_NOT||op==FBC_BOOL_NOT||op==FBC_BOOLIFY){unsigned slot=total+d-1;if(!frame_load(&n->code,0,slot,0))goto bad;if(op==FBC_I32_NEG){if(!emit(&n->code,"\xf7\xd8",2))goto bad;}else if(op==FBC_BIT_NOT){if(!emit(&n->code,"\xf7\xd0",2)||!frame_load(&n->code,2,slot,4)||!emit(&n->code,"\xf7\xd2",2)||!frame_store(&n->code,2,slot,4))goto bad;}else{if(!emit(&n->code,"\x0b\x85",2)||!e32(&n->code,(uint32_t)disp(slot,4))||!emit(&n->code,"\x85\xc0\x0f",3)||!e8(&n->code,op==FBC_BOOL_NOT?0x94:0x95)||!e8(&n->code,0xc0)||!emit(&n->code,"\x0f\xb6\xc0",3))goto bad;}if(!frame_store(&n->code,0,slot,0)||((op!=FBC_BIT_NOT)&&!zero_high(&n->code,slot)))goto bad;}
        else if(op==FBC_I64_NEG){unsigned slot=total+d-1;if(!frame_load(&n->code,0,slot,0)||!frame_load(&n->code,2,slot,4)||!emit(&n->code,"\xf7\xda\xf7\xd8\x83\xda\x00",7)||!frame_store(&n->code,0,slot,0)||!frame_store(&n->code,2,slot,4))goto bad;}
        else if(op==FBC_I32_TO_I64||op==FBC_I64_TO_I32){unsigned slot=total+d-1;if(!frame_load(&n->code,0,slot,0))goto bad;if(op==FBC_I32_TO_I64){if(!emit(&n->code,"\x99",1)||!frame_store(&n->code,0,slot,0)||!frame_store(&n->code,2,slot,4))goto bad;}else if(!frame_store(&n->code,0,slot,0)||!zero_high(&n->code,slot))goto bad;}
        else if((op>=FBC_F32_TO_F64&&op<=FBC_F64_TO_I32)||op==FBC_I64_TO_F32||op==FBC_I64_TO_F64||op==FBC_F32_TO_I64||op==FBC_F64_TO_I64){if(!emit_float_cast(n,op,total+d-1))goto bad;}
        else if(op==FBC_I64_ADD||op==FBC_I64_SUB||op==FBC_I64_AND||op==FBC_I64_OR||op==FBC_I64_XOR){unsigned l=s,r=s+1;if(!frame_load(&n->code,0,l,0)||!frame_load(&n->code,2,l,4)||!frame_load(&n->code,3,r,0)||!frame_load(&n->code,1,r,4))goto bad;const char *lo=op==FBC_I64_ADD?"\x03\xc3":op==FBC_I64_SUB?"\x2b\xc3":op==FBC_I64_AND?"\x23\xc3":op==FBC_I64_OR?"\x0b\xc3":"\x33\xc3";const char *hi=op==FBC_I64_ADD?"\x13\xd1":op==FBC_I64_SUB?"\x1b\xd1":op==FBC_I64_AND?"\x23\xd1":op==FBC_I64_OR?"\x0b\xd1":"\x33\xd1";if(!emit(&n->code,lo,2)||!emit(&n->code,hi,2)||!frame_store(&n->code,0,l,0)||!frame_store(&n->code,2,l,4))goto bad;}
        else if(op==FBC_I64_MUL){unsigned l=s,r=s+1;if(!frame_load(&n->code,2,l,4)||!frame_store(&n->code,2,scratch,0)||!frame_load(&n->code,3,r,0)||!frame_store(&n->code,3,scratch+1,0)||!frame_load(&n->code,1,r,4)||!frame_store(&n->code,1,scratch+2,0)||!frame_load(&n->code,0,l,0)||!frame_store(&n->code,0,scratch+3,0)||!frame_load(&n->code,0,l,0)||!frame_load(&n->code,3,r,0)||!emit(&n->code,"\xf7\xe3",2)||!frame_store(&n->code,0,l,0)||!frame_store(&n->code,2,l,4)||!frame_load(&n->code,0,scratch+3,0)||!frame_load(&n->code,3,scratch+2,0)||!emit(&n->code,"\xf7\xe3",2)||!frame_load(&n->code,1,l,4)||!emit(&n->code,"\x01\xc1",2)||!frame_store(&n->code,1,l,4)||!frame_load(&n->code,0,scratch,0)||!frame_load(&n->code,3,scratch+1,0)||!emit(&n->code,"\xf7\xe3",2)||!frame_load(&n->code,1,l,4)||!emit(&n->code,"\x01\xc1",2)||!frame_store(&n->code,1,l,4))goto bad;}
        else if(op==FBC_I64_DIV||op==FBC_I64_MOD){unsigned l=s,r=s+1;if(!e8(&n->code,0x6a)||!e8(&n->code,op==FBC_I64_DIV?0:1)||!native_push_value(&n->code,r)||!native_push_value(&n->code,l)||!emit_call_reloc(n,REL_DIVMOD,0)||!emit(&n->code,"\x83\xc4\x14",3)||!frame_store(&n->code,0,l,0)||!frame_store(&n->code,2,l,4))goto bad;}
        else if(op>=FBC_I64_EQ&&op<=FBC_I64_GE){unsigned l=s,r=s+1;if(!emit_i64_compare(&n->code,op,l,r)||!frame_store(&n->code,0,l,0)||!zero_high(&n->code,l))goto bad;}
        else if(op==FBC_I64_SHL||op==FBC_I64_SHR){
            unsigned l=s,r=s+1;size_t highzero,countok,large,done;
            if(!frame_load(&n->code,0,l,0)||!frame_load(&n->code,2,l,4)||!frame_load(&n->code,3,r,0)||!frame_load(&n->code,1,r,4)||!emit(&n->code,"\x85\xc9",2)||!emit_local_jcc(&n->code,0x84,&highzero)||!emit_native_abort(&n->code)){fprintf(stderr,"ACABFP: i64 shift setup emission failed\n");goto bad;}
            size_t after_high=n->code.n;
            if(!patch_local_branch(&n->code,highzero,after_high)||!emit(&n->code,"\x83\xfb\x3f",3)||!emit_local_jcc(&n->code,0x86,&countok)||!emit_native_abort(&n->code)||!patch_local_branch(&n->code,countok,n->code.n)||!emit(&n->code,"\x89\xd9\x83\xfb\x20",5)||!emit_local_jcc(&n->code,0x83,&large)){fprintf(stderr,"ACABFP: i64 shift range emission failed\n");goto bad;}
            if(op==FBC_I64_SHL){if(!emit(&n->code,"\x0f\xa5\xc2\xd3\xe0",5)){fprintf(stderr,"ACABFP: i64 left-shift emission failed\n");goto bad;}}else if(!emit(&n->code,"\x0f\xad\xd0\xd3\xfa",5)){fprintf(stderr,"ACABFP: i64 right-shift emission failed\n");goto bad;}
            if(!emit_local_jmp(&n->code,&done)){fprintf(stderr,"ACABFP: i64 shift branch emission failed\n");goto bad;}size_t large_at=n->code.n;
            if(op==FBC_I64_SHL){if(!emit(&n->code,"\x89\xc2\x31\xc0\x83\xe1\x1f\xd3\xe2",9)){fprintf(stderr,"ACABFP: i64 left-shift wide emission failed\n");goto bad;}}else if(!emit(&n->code,"\x89\xd0\x83\xe1\x1f\xd3\xf8\xc1\xfa\x1f",10)){fprintf(stderr,"ACABFP: i64 right-shift wide emission failed\n");goto bad;}
            size_t done_at=n->code.n;if(!patch_local_branch(&n->code,large,large_at)||!patch_local_branch(&n->code,done,done_at)||!frame_store(&n->code,0,l,0)||!frame_store(&n->code,2,l,4)){fprintf(stderr,"ACABFP: i64 shift branch fixup failed\n");goto bad;}}
        else {fprintf(stderr,"ACABFP: native backend does not support FBC opcode 0x%02x yet\n",op);goto bad;}
        (void)push;(void)native_start;pc+=len;
    }
    n->fn[fi].code_len=n->code.n-n->fn[fi].code_off;
    for(size_t i=first_branch;i<n->nb;i++){Branch *br=&n->br[i];if(br->target>=f->len||map[br->target]==UINT_MAX){fprintf(stderr,"ACABFP: branch target %lu is not a native instruction boundary\n",(unsigned long)br->target);goto bad;}int64_t dest=(int64_t)n->fn[fi].code_off+map[br->target];int64_t delta=dest-(int64_t)(br->at+4);if(delta<INT32_MIN||delta>INT32_MAX){fprintf(stderr,"ACABFP: branch displacement out of range\n");goto bad;}abf_wr32(n->code.p+br->at,(uint32_t)(int32_t)delta);}
    n->nb=first_branch;free(depth);free(map);return 1;
bad:fprintf(stderr,"ACABFP: function %u, FBC offset %lu, opcode 0x%02x could not be lowered\n",fi,(unsigned long)last_pc,last_op);free(depth);free(map);return 0;
}
static int append_print_helper(Native *n,size_t *helper_off)
{
    *helper_off=n->code.n;const unsigned char p[]={0x55,0x89,0xe5,0x53,0x51,0x8b,0x5d,0x08,0x31,0xc9,0x80,0x3c,0x0b,0x00,0x74,0x03,0x41,0xeb,0xf7,0xb8,0x03,0x00,0x00,0x00,0xcd,0x80,0xbb,0x0a,0x00,0x00,0x00,0xb8,0x01,0x00,0x00,0x00,0xcd,0x80,0x59,0x5b,0xc9,0xc3};return emit(&n->code,p,sizeof p);
}
static int compile_native(VM *v,Native *n)
{
    n->fn=(NativeFunction*)calloc(v->nfuncs?v->nfuncs:1,sizeof *n->fn);n->str_off=(unsigned*)calloc(v->nstrings?v->nstrings:1,sizeof(unsigned));if(!n->fn||!n->str_off)return 0;
    const double bounds[4]={-2147483648.0,2147483647.0,-9223372036854775808.0,9223372036854775808.0};if(!emit(&n->data,bounds,sizeof bounds))return 0;
    /* Entry veneer: invoke main with the native cdecl ABI, then exit through
       Merlin's user syscall ABI. */
    if(!e8(&n->code,0xe8))return 0;size_t entry_call=n->code.n;if(!e32(&n->code,0)||!emit(&n->code,"\x89\xc3\xb8\x02\x00\x00\x00\xcd\x80\xf4",10))return 0;
    if(!add_reloc(n,entry_call,REL_FUNC,(unsigned)(find_func(v,"main")<0?UINT_MAX:find_func(v,"main")),0))return 0;
    for(unsigned fi=0;fi<v->nfuncs;fi++)if(!compile_function(n,v,fi))return 0;
    size_t print_off=0,divmod_off=0;int have_print=0,have_divmod=0;for(unsigned i=0;i<v->nimports;i++){const char *name=vstr(v,v->imports[i].name);if(!strcmp(name,"std.print")||!strcmp(name,"__print")||!strcmp(name,"print")||!strcmp(name,"print_var")){have_print=1;break;}}for(unsigned i=0;i<v->nfuncs&&!have_divmod;i++){Function *f=&v->funcs[i];for(size_t p=f->off;p<(size_t)f->off+f->len;p+=insn_len(v->sec[6].p[p]))if(v->sec[6].p[p]==FBC_I64_DIV||v->sec[6].p[p]==FBC_I64_MOD){have_divmod=1;break;}}if(have_print&&!append_print_helper(n,&print_off))return 0;if(have_divmod&&!append_i64_divmod_helper(n,&divmod_off))return 0;
    /* Globals are stable writable data, followed by NUL-terminated string
       constants. The checked FBC string table remains the single source. */
    while(n->data.n&7u)if(!e8(&n->data,0))return 0;unsigned global_data=(unsigned)n->data.n;if(v->nglobals>(SIZE_MAX/8)||!code_need(&n->data,(size_t)v->nglobals*8))return 0;memset(n->data.p+n->data.n,0,(size_t)v->nglobals*8);n->data.n+=(size_t)v->nglobals*8;
    for(unsigned i=0;i<v->nstrings;i++){if(n->data.n>UINT_MAX)return 0;n->str_off[i]=(unsigned)n->data.n;if(v->strings[i].n>SIZE_MAX-n->data.n-1||!emit(&n->data,v->strings[i].p,v->strings[i].n)||!e8(&n->data,0))return 0;}
    size_t data_abs=n->code.n;
    for(unsigned i=0;i<v->nglobals;i++){Global *g=&v->globals[i];if(g->init==FBC_NO_INDEX)continue;Constant *c=&v->constants[g->init];uint64_t bits=0;if(c->kind==6){unsigned sid=rd32(c->data);if(sid>=v->nstrings)return 0;bits=UINT64_C(0x40000000)+(uint64_t)data_abs+n->str_off[sid];}else if(c->len)memcpy(&bits,c->data,c->len);abf_wr32(n->data.p+global_data+i*8,(uint32_t)bits);abf_wr32(n->data.p+global_data+i*8+4,(uint32_t)(bits>>32));}
    /* Resolve direct calls and absolute data references. Branches are resolved
       at the end of their function while its FBC-to-native offset map exists. */
    for(size_t i=0;i<n->nr;i++){Reloc *r=&n->rel[i];if(r->kind==REL_FUNC){if(r->id>=v->nfuncs)return 0;int64_t delta=(int64_t)n->fn[r->id].code_off-(int64_t)(r->at+4);abf_wr32(n->code.p+r->at,(uint32_t)(int32_t)delta);}else if(r->kind==REL_PRINT){if(!have_print)return 0;int64_t delta=(int64_t)print_off-(int64_t)(r->at+4);abf_wr32(n->code.p+r->at,(uint32_t)(int32_t)delta);}else if(r->kind==REL_DIVMOD){if(!have_divmod)return 0;int64_t delta=(int64_t)divmod_off-(int64_t)(r->at+4);abf_wr32(n->code.p+r->at,(uint32_t)(int32_t)delta);}else if(r->kind==REL_STRING){if(r->id>=v->nstrings)return 0;uint64_t addr=UINT64_C(0x40000000)+data_abs+n->str_off[r->id]+r->add;if(addr>UINT32_MAX)return 0;abf_wr32(n->code.p+r->at,(uint32_t)addr);}else if(r->kind==REL_GLOBAL){if(r->id>=v->nglobals)return 0;uint64_t addr=UINT64_C(0x40000000)+data_abs+global_data+(uint64_t)r->id*8+r->add;if(addr>UINT32_MAX)return 0;abf_wr32(n->code.p+r->at,(uint32_t)addr);}else if(r->kind==REL_BOUND){if(r->id>=4)return 0;uint64_t addr=UINT64_C(0x40000000)+data_abs+(uint64_t)r->id*8+r->add;if(addr>UINT32_MAX)return 0;abf_wr32(n->code.p+r->at,(uint32_t)addr);}}
    if(data_abs+n->data.n>1024u*1024u)return 0;return 1;
}

static int write_xf(const char *path,Native *n)
{
    size_t image=n->code.n+n->data.n;if(image==0||image>1024u*1024u)return 0;FILE *f=fopen(path,"wb");if(!f){perror(path);return 0;}unsigned char h[28]={0};memcpy(h,"MRLN",4);abf_wr32(h+4,1);abf_wr32(h+8,28);abf_wr32(h+12,(unsigned)image);abf_wr32(h+16,0);abf_wr32(h+20,0);abf_wr32(h+24,65536);int ok=fwrite(h,1,sizeof h,f)==sizeof h&&fwrite(n->code.p,1,n->code.n,f)==n->code.n&&fwrite(n->data.p,1,n->data.n,f)==n->data.n;if(fclose(f))ok=0;if(!ok){remove(path);return 0;}printf("ACABFP: native Merlin i386 image written to %s (%lu bytes)\n",path,(unsigned long)(sizeof h+image));return 1;
}
static uint32_t file_hash(const char *path)
{FILE *f=fopen(path,"rb");if(!f)return 0;uint32_t h=2166136261u;const unsigned char *abi=(const unsigned char*)ABF_AOT_CACHE_ABI;for(size_t i=0;i<sizeof(ABF_AOT_CACHE_ABI)-1;i++){h^=abi[i];h*=16777619u;}unsigned char b[4096];size_t n;while((n=fread(b,1,sizeof b,f))!=0)for(size_t i=0;i<n;i++){h^=b[i];h*=16777619u;}fclose(f);return h;}
static int cache_path(const char *input,char *out,size_t cap)
{const char *base=input;for(const char *p=input;*p;p++)if(*p=='/'||*p=='\\')base=p+1;if(!*base)return 0;int n=snprintf(out,cap,"/var/cache/aot/%s.xf",base);return n>0&&(size_t)n<cap;}
static int stamp_path(const char *cache,char *out,size_t cap)
{
    size_t n=strlen(cache);
    /* MerlinFS caps complete paths at 31 bytes. Replacing the .xf suffix
       keeps the sidecar inside that limit for every cache name that fits. */
    if(n<3||strcmp(cache+n-3,".xf")||n-3+2>=cap)return 0;
    memcpy(out,cache,n-3);out[n-3]='.';out[n-2]='h';out[n-1]=0;return 1;
}
#ifdef MERLINOS
static int cache_matches(const char *cache,uint32_t hash)
{char stamp[160],text[32];if(!stamp_path(cache,stamp,sizeof stamp)||merlin_fs_type(cache)!=1||merlin_fs_type(stamp)!=1)return 0;FILE *f=fopen(stamp,"rb");if(!f)return 0;size_t n=fread(text,1,sizeof text-1,f);fclose(f);text[n]=0;unsigned long old=0;return sscanf(text,"%lx",&old)==1&&(uint32_t)old==hash;}
static int ensure_cache_dirs(void)
{const char *dirs[]={"/var","/var/cache","/var/cache/aot"};for(unsigned i=0;i<3;i++)if(merlin_fs_type(dirs[i])!=2&&merlin_fs_mkdir(dirs[i])!=1)return 0;return 1;}
#endif
static int run_native(const char *path,const char *arg)
{
#ifdef MERLINOS
    int pid=merlin_spawn_waitable(path,arg),status=0;if(pid<=0||merlin_waitpid(pid,&status)<=0){fprintf(stderr,"ACABFP: could not run native image %s\n",path);return 1;}return status;
#else
    (void)path;(void)arg;fputs("ACABFP: running generated .xf is supported only inside MerlinOS\n",stderr);return 2;
#endif
}
int main(int argc,char **argv)
{
    int cache_run=0,hash_only=0;const char *input=NULL,*output=NULL;for(int i=1;i<argc;i++){if(!strcmp(argv[i],"--help")||!strcmp(argv[i],"-h")){puts("ACABFP native compiler\nusage: acabfp [--cache-run] input.abf [-o output.xf]\n       acabfp --hash input.abf\nThe MerlinOS cache is /var/cache/aot/<input>.abf.xf.");return 0;}if(!strcmp(argv[i],"--cache-run")){cache_run=1;continue;}if(!strcmp(argv[i],"--hash")){hash_only=1;continue;}if(!strcmp(argv[i],"-o")){if(++i>=argc){fputs("ACABFP: -o needs an output path\n",stderr);return 2;}output=argv[i];continue;}if(argv[i][0]=='-'||input){fputs("ACABFP: expected one ABF input\n",stderr);return 2;}input=argv[i];}
    if(!input){fputs("usage: acabfp [--cache-run] input.abf [-o output.xf]\n",stderr);return 2;}
    if(hash_only){uint32_t h=file_hash(input);if(!h){fprintf(stderr,"ACABFP: cannot read %s\n",input);return 1;}printf("%08lx\n",(unsigned long)h);return 0;}
    char cache[160],stamp[180];
#ifdef MERLINOS
    if(!output){if(!ensure_cache_dirs()||!cache_path(input,cache,sizeof cache)){fputs("ACABFP: cannot create AOT cache directory\n",stderr);return 1;}output=cache;cache_run=1;}
    if(cache_run){uint32_t h=file_hash(input);if(!h){fprintf(stderr,"ACABFP: cannot read %s\n",input);return 1;}if(cache_matches(output,h)){puts("ACABFP: using verified cached native image");return run_native(output,NULL);}}
#else
    if(!output){size_t z=strlen(input);if(z>=4&&!strcmp(input+z-4,".abf")&&z<sizeof cache-3){size_t n=z-4;memcpy(cache,input,n);memcpy(cache+n,".xf",4);output=cache;}else output="a.xf";}
    (void)cache_run;
#endif
    VM v={0};if(!load_abf(&v,input)){cleanup(&v);return 1;}Native n={0};if(find_func(&v,"main")<0){fputs("ACABFP: ABF image has no main()\n",stderr);cleanup(&v);return 1;}if(!compile_native(&v,&n)){fputs("ACABFP: native code generation failed; unsupported instruction or size limit\n",stderr);free(n.code.p);free(n.data.p);free(n.rel);free(n.br);free(n.fn);free(n.str_off);cleanup(&v);return 1;}
    int ok=write_xf(output,&n);free(n.code.p);free(n.data.p);free(n.rel);free(n.br);free(n.fn);free(n.str_off);cleanup(&v);if(!ok){fprintf(stderr,"ACABFP: could not write %s\n",output);return 1;}
#ifdef MERLINOS
    if(cache_run){uint32_t h=file_hash(input);if(!stamp_path(output,stamp,sizeof stamp)){fputs("ACABFP: invalid cache stamp path\n",stderr);return 1;}FILE *sf=fopen(stamp,"wb");if(!sf){fputs("ACABFP: could not write cache hash\n",stderr);return 1;}fprintf(sf,"%08lx\n",(unsigned long)h);if(fclose(sf)){fputs("ACABFP: could not finish cache hash\n",stderr);return 1;}return run_native(output,NULL);}
#endif
    return 0;
}
