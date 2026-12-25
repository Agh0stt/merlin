/* Checked FBC linker and stack-to-register ABF v1 compiler. */
#define main fbc_reference_main
#include "../flvm/flvm.c"
#undef main
#include "abf.h"

#define ABF_MAX_MODULES 64u
#define ABF_MAX_RECORDS 1000000u

typedef struct { unsigned char *p; size_t n, cap; } Buf;
typedef struct { const unsigned char *p; size_t n; } OutString;
typedef struct { unsigned kind, flags, len; unsigned char data[8]; } OutConst;
typedef struct { unsigned name, type, init, flags; } OutGlobal;
typedef struct { unsigned name, result, argc, flags; unsigned *args; } OutImport;
typedef struct { unsigned kind, flags, fields, name, elem; unsigned *names, *types; } OutType;
typedef struct {
    VM vm;
    const char *path;
    unsigned *strings, *constants, *types, *imports, *globals, *functions;
} Module;
typedef struct {
    OutString *strings; unsigned ns, cs;
    OutConst *constants; unsigned nc, cc;
    OutType *types; unsigned nt, ct;
    OutImport *imports; unsigned ni, ci;
    OutGlobal *globals; unsigned ng, cg;
    unsigned *function_module, *function_local; unsigned nf, cf;
    Buf code, lines;
} Output;

static int reserve(Buf *b, size_t add)
{
    if (add > SIZE_MAX - b->n) return 0;
    size_t need = b->n + add;
    if (need <= b->cap) return 1;
    size_t cap = b->cap ? b->cap : 256;
    while (cap < need) { if (cap > SIZE_MAX / 2) { cap = need; break; } cap *= 2; }
    unsigned char *p = (unsigned char *)realloc(b->p, cap);
    if (!p) return 0;
    b->p = p; b->cap = cap; return 1;
}
static int bytes(Buf *b, const void *p, size_t n)
{ if (!reserve(b,n)) return 0; if(n)memcpy(b->p+b->n,p,n); b->n+=n; return 1; }
static int u8(Buf *b, unsigned x) { unsigned char q=(unsigned char)x; return bytes(b,&q,1); }
static int u16(Buf *b, unsigned x) { unsigned char q[2]; abf_wr16(q,(uint16_t)x); return bytes(b,q,2); }
static int u32(Buf *b, unsigned x) { unsigned char q[4]; abf_wr32(q,(uint32_t)x); return bytes(b,q,4); }
static int pad4(Buf *b) { while (b->n & 3u) if(!u8(b,0))return 0; return 1; }
static void fail(const char *s) { fprintf(stderr,"fbc2abf: %s\n",s); }
static int grow(void **p, unsigned *cap, unsigned need, size_t elem)
{
    if (need <= *cap) return 1;
    unsigned nc=*cap?*cap:32;
    while(nc<need){if(nc>UINT_MAX/2){nc=need;break;}nc*=2;}
    if ((size_t)nc > SIZE_MAX/elem) return 0;
    void *q=realloc(*p,(size_t)nc*elem); if(!q)return 0; *p=q; *cap=nc; return 1;
}
static int string_equal(OutString *s, const unsigned char *p, size_t n)
{ return s->n==n && (!n || !memcmp(s->p,p,n)); }
static unsigned add_string(Output *o, const unsigned char *p, size_t n)
{
    for(unsigned i=0;i<o->ns;i++)if(string_equal(&o->strings[i],p,n))return i;
    if(o->ns>=ABF_MAX_RECORDS||!grow((void**)&o->strings,&o->cs,o->ns+1,sizeof *o->strings))return UINT_MAX;
    unsigned char *copy=(unsigned char*)malloc(n?n:1);if(!copy)return UINT_MAX;
    if(n)memcpy(copy,p,n);o->strings[o->ns]=(OutString){copy,n};return o->ns++;
}
static unsigned map_string(Output *o, Module *m, unsigned id)
{ if(id>=m->vm.nstrings)return UINT_MAX;return m->strings[id]; }
static unsigned map_type(const Module *m, unsigned id)
{ return id<0x100?id:m->types[id-0x100]; }
static unsigned add_constant(Output *o, unsigned kind, unsigned flags,
                             const unsigned char *data, unsigned len)
{
    for(unsigned i=0;i<o->nc;i++)if(o->constants[i].kind==kind&&o->constants[i].flags==flags&&o->constants[i].len==len&&(!len||!memcmp(o->constants[i].data,data,len)))return i;
    if(o->nc>=ABF_MAX_RECORDS||!grow((void**)&o->constants,&o->cc,o->nc+1,sizeof *o->constants))return UINT_MAX;
    OutConst *c=&o->constants[o->nc];memset(c,0,sizeof *c);c->kind=kind;c->flags=flags;c->len=len;if(len)memcpy(c->data,data,len);return o->nc++;
}
static int import_equal(const OutImport *a, unsigned name, unsigned result,
                        unsigned argc, const unsigned *args)
{ if(a->name!=name||a->result!=result||a->argc!=argc)return 0;for(unsigned i=0;i<argc;i++)if(a->args[i]!=args[i])return 0;return 1; }
static unsigned add_import(Output *o,unsigned name,unsigned result,unsigned argc,const unsigned *args)
{
    for(unsigned i=0;i<o->ni;i++)if(import_equal(&o->imports[i],name,result,argc,args))return i;
    if(o->ni>=ABF_MAX_RECORDS||!grow((void**)&o->imports,&o->ci,o->ni+1,sizeof *o->imports))return UINT_MAX;
    OutImport *x=&o->imports[o->ni];memset(x,0,sizeof *x);x->name=name;x->result=result;x->argc=argc;x->flags=0;
    if(argc){x->args=(unsigned*)malloc((size_t)argc*sizeof(unsigned));if(!x->args)return UINT_MAX;memcpy(x->args,args,(size_t)argc*sizeof(unsigned));}
    return o->ni++;
}
static int same_signature(const Module *function_module,const Function *f,
                          const Module *import_module,const Import *im)
{
    if(f->argc!=im->argc||map_type(function_module,f->result)!=
       map_type(import_module,im->result))return 0;
    for(unsigned i=0;i<f->argc;i++)
        if(map_type(function_module,f->slot_types[i])!=
           map_type(import_module,im->args[i]))return 0;
    return 1;
}
static int import_symbol_matches(const char *import_name,const char *function_name)
{
    if(!strcmp(import_name,function_name))return 1;
    size_t in=strlen(import_name),fn=strlen(function_name);
    if(in<=fn+1||import_name[fn]!='/'||memcmp(import_name,function_name,fn))return 0;
    for(size_t i=fn+1;i<in;i++)if(import_name[i]<'0'||import_name[i]>'9')return 0;
    return 1;
}
static int find_external_function(Output *o,Module *mods,unsigned mod_count,
                                  unsigned from_mod,const Import *im,const char *name)
{
    Module *import_module=&mods[from_mod];
    for(unsigned i=0;i<o->nf;i++){
        Module *m=&mods[o->function_module[i]];Function *f=&m->vm.funcs[o->function_local[i]];
        if(import_symbol_matches(name,vstr(&m->vm,f->name))&&
           same_signature(m,f,import_module,im))return (int)i;
    }
    (void)mod_count;return -1;
}
static int insn_effect(VM *v,Function *f,size_t pc,unsigned *pop,unsigned *push)
{
    unsigned op=v->sec[6].p[pc];*pop=*push=0;
    if(op==FBC_PUSH_CONST||op==FBC_PUSH_NULL||op==FBC_LOAD_LOCAL||op==FBC_LOAD_GLOBAL)*push=1;
    else if(op==FBC_STORE_LOCAL||op==FBC_STORE_GLOBAL||op==FBC_POP||is_cond_branch(op)||op==FBC_RET)*pop=1;
    else if(op==FBC_DUP)*pop=1,*push=2;
    else if(is_binary(op))*pop=2,*push=1;
    else if(op==FBC_ARRAY_GET)*pop=2,*push=1;
    else if(op==FBC_ARRAY_SET||op==FBC_FIELD_SET)*pop=op==FBC_ARRAY_SET?3:2;
    else if(op==FBC_NEW_ARRAY)*pop=rd16(v->sec[6].p+pc+5),*push=1;
    else if(op==FBC_NEW_STRUCT)*push=1;
    else if(op==FBC_CALL){unsigned id=rd32(v->sec[6].p+pc+1);*pop=v->funcs[id].argc;*push=type_kind(v,v->funcs[id].result)!=FBC_T_VOID;}
    else if(op==FBC_CALL_IMPORT){unsigned id=rd32(v->sec[6].p+pc+1);*pop=v->imports[id].argc;*push=type_kind(v,v->imports[id].result)!=FBC_T_VOID;}
    else if(op==FBC_RET_VOID||op==FBC_TRAP||op==FBC_JMP||op==FBC_NOP){}
    else if(op==FBC_STR_LEN||op==FBC_ARRAY_LEN||op==FBC_FIELD_GET)*pop=1,*push=1;
    else if(op==FBC_STR_CONCAT||op==FBC_STR_EQ)*pop=2,*push=1;
    else if((op>=FBC_I32_NEG&&op<=FBC_I32_GE)||(op>=FBC_I64_NEG&&op<=FBC_I64_GE)||
            (op>=FBC_F32_NEG&&op<=FBC_F32_GE)||(op>=FBC_F64_NEG&&op<=FBC_F64_GE)||
            (op>=FBC_I32_TO_I64&&op<=FBC_F64_TO_I32)||(op>=FBC_I32_AND&&op<=FBC_I32_SHR)||
            (op>=FBC_I64_AND&&op<=FBC_I64_SHR)||(op>=FBC_I64_TO_F32&&op<=FBC_BOOLIFY)||
            op==FBC_ARRAY_LEN||op==FBC_FIELD_GET)*pop=1,*push=1;
    else return 0;
    (void)f;return 1;
}
static int compute_depths(VM *v,unsigned fi,int **out_depth,unsigned **out_map,unsigned *out_count)
{
    Function *f=&v->funcs[fi];const unsigned char *code=v->sec[6].p;unsigned char *boundary=(unsigned char*)calloc((size_t)f->len+1,1);
    int *depth=(int*)malloc(((size_t)f->len+1)*sizeof(int));size_t *queue=(size_t*)malloc(((size_t)f->len+1)*sizeof(size_t));
    unsigned *map=(unsigned*)malloc(((size_t)f->len+1)*sizeof(unsigned));if(!boundary||!depth||!queue||!map){free(boundary);free(depth);free(queue);free(map);return 0;}
    for(size_t i=0;i<=f->len;i++){depth[i]=-1;map[i]=UINT_MAX;}
    size_t pc=f->off,end=pc+f->len;unsigned count=0;while(pc<end){unsigned len=insn_len(code[pc]);if(!len||len>end-pc)goto bad;boundary[pc-f->off]=1;map[pc-f->off]=count++;pc+=len;}if(pc!=end)goto bad;boundary[f->len]=1;map[f->len]=count;
    size_t qh=0,qt=0;depth[0]=0;queue[qt++]=f->off;
    while(qh<qt){pc=queue[qh++];unsigned op=code[pc],len=insn_len(op),pop,push;if(!insn_effect(v,f,pc,&pop,&push))goto bad;int d=depth[pc-f->off];if(d<(int)pop)goto bad;int nd=d-(int)pop+(int)push;if(nd>f->max_stack||nd>65535)goto bad;
        size_t succ[2];unsigned n=0;if(op==FBC_JMP||is_cond_branch(op)){int32_t rel=(int32_t)rd32(code+pc+1);int64_t dst=(int64_t)pc+5+rel;if(dst<(int64_t)f->off||dst>=(int64_t)end||!boundary[(size_t)dst-f->off])goto bad;succ[n++]=(size_t)dst;if(op!=FBC_JMP&&pc+len<end)succ[n++]=pc+len;}
        else if(op!=FBC_RET&&op!=FBC_RET_VOID&&op!=FBC_TRAP&&pc+len<end)succ[n++]=pc+len;
        for(unsigned j=0;j<n;j++){size_t rel=succ[j]-f->off;if(depth[rel]<0){depth[rel]=nd;queue[qt++]=succ[j];}else if(depth[rel]!=nd)goto bad;}
    }
    free(boundary);free(queue);*out_depth=depth;*out_map=map;*out_count=count;return 1;
bad: free(boundary);free(depth);free(queue);free(map);return 0;
}
static int emit_abf_insn(Buf *b,unsigned op,unsigned dst,unsigned a,unsigned bb,
                         unsigned c,unsigned aux,unsigned imm)
{
    return u8(b,op)&&u8(b,0)&&u16(b,dst)&&u16(b,a)&&u16(b,bb)&&u16(b,c)&&u16(b,aux)&&u32(b,imm);
}
static int translate_function(Output *o,Module *mods,unsigned nm,unsigned modid,
                              unsigned localid,unsigned global_fid)
{
    Module *m=&mods[modid];VM *v=&m->vm;Function *f=&v->funcs[localid];const unsigned char *code=v->sec[6].p;
    int *depth=NULL;unsigned *map=NULL,count=0;if(!compute_depths(v,localid,&depth,&map,&count))return 0;
    size_t start=f->off,end=start+f->len;unsigned regs=f->argc+f->nlocals+f->max_stack;if(regs>65535){free(depth);free(map);return 0;}unsigned base=f->argc+f->nlocals;
    unsigned out_code_off=(unsigned)o->code.n;
    for(size_t pc=start;pc<end;){unsigned op=code[pc],len=insn_len(op),pop=0,push=0;if(depth[pc-start]<0){if(!emit_abf_insn(&o->code,ABF_NOP,ABF_NO_REG,ABF_NO_REG,ABF_NO_REG,ABF_NO_REG,0,0)){free(depth);free(map);return 0;}pc+=len;continue;}unsigned d=(unsigned)depth[pc-start];if(!insn_effect(v,f,pc,&pop,&push)){free(depth);free(map);return 0;}unsigned s=base+d-pop,dst=ABF_NO_REG,a=ABF_NO_REG,b=ABF_NO_REG,c=ABF_NO_REG,aux=0,imm=0,abop=op;
        switch(op){
        case FBC_NOP: abop=ABF_NOP;break;
        case FBC_PUSH_CONST: abop=ABF_LOAD_CONST;dst=base+d;imm=m->constants[rd32(code+pc+1)];break;
        case FBC_PUSH_NULL: abop=ABF_LOAD_NULL;dst=base+d;break;
        case FBC_LOAD_LOCAL: abop=ABF_MOVE;dst=base+d;a=rd16(code+pc+1);break;
        case FBC_STORE_LOCAL: abop=ABF_MOVE;dst=rd16(code+pc+1);a=base+d-1;break;
        case FBC_LOAD_GLOBAL: abop=ABF_LOAD_GLOBAL;dst=base+d;imm=m->globals[rd32(code+pc+1)];break;
        case FBC_STORE_GLOBAL: abop=ABF_STORE_GLOBAL;a=base+d-1;imm=m->globals[rd32(code+pc+1)];break;
        case FBC_DUP: abop=ABF_MOVE;dst=base+d;a=base+d-1;break;
        case FBC_POP: abop=ABF_NOP;break;
        case FBC_JMP: case FBC_JMP_IF_FALSE: case FBC_JMP_IF_TRUE:{int32_t rel=(int32_t)rd32(code+pc+1);size_t target=(size_t)((int64_t)(pc-f->off)+5+rel);imm=map[target];if(op!=FBC_JMP)a=base+d-1;break;}
        case FBC_CALL: {unsigned id=rd32(code+pc+1),argc=code[pc+5];Function *callee=&v->funcs[id];unsigned midx=m->functions[id];abop=ABF_CALL;dst=type_kind(v,callee->result)==FBC_T_VOID?ABF_NO_REG:s;a=s;aux=argc;imm=midx;break;}
        case FBC_CALL_IMPORT: {unsigned id=rd32(code+pc+1),argc=code[pc+5];Import *im=&v->imports[id];const char *nmstr=vstr(v,im->name);int fid=find_external_function(o,mods,nm,modid,im,nmstr);a=s;dst=type_kind(v,im->result)==FBC_T_VOID?ABF_NO_REG:s;aux=argc;if(fid>=0){abop=ABF_CALL;imm=(unsigned)fid;}else{abop=ABF_CALL_IMPORT;imm=m->imports[id];}break;}
        case FBC_NEW_ARRAY: abop=ABF_NEW_ARRAY;dst=s;a=s;aux=rd16(code+pc+5);imm=map_type(m,rd32(code+pc+1));break;
        case FBC_ARRAY_GET: abop=ABF_ARRAY_GET;dst=s;a=s;b=s+1;break;
        case FBC_ARRAY_SET: abop=ABF_ARRAY_SET;a=s;b=s+1;c=s+2;break;
        case FBC_NEW_STRUCT: abop=FBC_NEW_STRUCT;dst=base+d;imm=map_type(m,rd32(code+pc+1));break;
        case FBC_FIELD_GET: abop=FBC_FIELD_GET;dst=s;a=s;aux=rd16(code+pc+5);imm=map_type(m,rd32(code+pc+1));break;
        case FBC_FIELD_SET: abop=FBC_FIELD_SET;a=s;b=s+1;aux=rd16(code+pc+5);imm=map_type(m,rd32(code+pc+1));break;
        case FBC_ARRAY_LEN: case FBC_STR_LEN: case FBC_I32_NEG: case FBC_I64_NEG: case FBC_F32_NEG: case FBC_F64_NEG:
        case FBC_I32_TO_I64: case FBC_I64_TO_I32: case FBC_F32_TO_F64: case FBC_F64_TO_F32: case FBC_I32_TO_F32: case FBC_I32_TO_F64: case FBC_F32_TO_I32: case FBC_F64_TO_I32:
        case FBC_I64_TO_F32: case FBC_I64_TO_F64: case FBC_F32_TO_I64: case FBC_F64_TO_I64: case FBC_BIT_NOT: case FBC_BOOL_NOT: case FBC_BOOLIFY:
            dst=s;a=s;break;
        case FBC_RET: abop=ABF_RET;a=base+d-1;break;
        case FBC_RET_VOID: abop=ABF_RET_VOID;break;
        case FBC_TRAP: abop=ABF_TRAP;break;
        default:
            if(is_binary(op)){dst=s;a=s;b=s+1;}
            else {free(depth);free(map);return 0;}
            break;
        }
        if(!emit_abf_insn(&o->code,abop,dst,a,b,c,aux,imm)){free(depth);free(map);return 0;}
        pc+=len;
    }
    (void)global_fid;free(depth);free(map);return o->code.n-out_code_off==(size_t)count*ABF_INSN_SIZE;
}

static int prune_unused_imports(Output *o)
{
    if(!o->ni)return 1;
    unsigned char *used=(unsigned char*)calloc(o->ni,1);
    unsigned *remap=(unsigned*)malloc((size_t)o->ni*sizeof *remap);
    if(!used||!remap){free(used);free(remap);return 0;}
    if(o->code.n%ABF_INSN_SIZE){free(used);free(remap);return 0;}
    for(size_t pc=0;pc<o->code.n;pc+=ABF_INSN_SIZE){
        if(o->code.p[pc]!=ABF_CALL_IMPORT)continue;
        unsigned id=rd32(o->code.p+pc+12);
        if(id>=o->ni){free(used);free(remap);return 0;}
        used[id]=1;
    }
    unsigned count=0;
    for(unsigned i=0;i<o->ni;i++){
        if(!used[i]){free(o->imports[i].args);o->imports[i].args=NULL;remap[i]=UINT_MAX;continue;}
        remap[i]=count;
        if(count!=i){o->imports[count]=o->imports[i];o->imports[i].args=NULL;}
        count++;
    }
    for(size_t pc=0;pc<o->code.n;pc+=ABF_INSN_SIZE){
        if(o->code.p[pc]!=ABF_CALL_IMPORT)continue;
        unsigned id=rd32(o->code.p+pc+12);
        if(id>=o->ni||remap[id]==UINT_MAX){free(used);free(remap);return 0;}
        abf_wr32(o->code.p+pc+12,remap[id]);
    }
    o->ni=count;
    free(used);free(remap);return 1;
}

static int append_section(Buf *out,Buf *section)
{ return bytes(out,section->p,section->n); }
static void buf_free(Buf *b){free(b->p);memset(b,0,sizeof *b);}
static int build_output(Output *o,Module *mods,unsigned nm,const char *path)
{
    Buf sec[8]={{0}},file={0};unsigned *codeoffs=(unsigned*)calloc(o->nf?o->nf:1,sizeof(unsigned));unsigned *codelens=(unsigned*)calloc(o->nf?o->nf:1,sizeof(unsigned));if(!codeoffs||!codelens)goto bad;
    /* Functions were translated in global function order; collect their byte ranges. */
    unsigned fi=0;for(unsigned mi=0;mi<nm;mi++)for(unsigned li=0;li<mods[mi].vm.nfuncs;li++,fi++){Function *f=&mods[mi].vm.funcs[li];unsigned count=0;for(size_t p=f->off;p<f->off+f->len;p+=insn_len(mods[mi].vm.sec[6].p[p]))count++;codelens[fi]=count*ABF_INSN_SIZE;codeoffs[fi]=fi?codeoffs[fi-1]+codelens[fi-1]:0;}
    if(!u32(&sec[0],o->ns))goto bad;for(unsigned i=0;i<o->ns;i++)if(o->strings[i].n>UINT_MAX||!u32(&sec[0],(unsigned)o->strings[i].n)||!bytes(&sec[0],o->strings[i].p,o->strings[i].n))goto bad;
    if(!u32(&sec[1],o->nc))goto bad;for(unsigned i=0;i<o->nc;i++){OutConst *c=&o->constants[i];if(!u8(&sec[1],c->kind)||!u8(&sec[1],c->flags)||!u16(&sec[1],c->len)||!bytes(&sec[1],c->data,c->len)||!pad4(&sec[1]))goto bad;}
    if(!u32(&sec[2],o->nt))goto bad;for(unsigned i=0;i<o->nt;i++){OutType *t=&o->types[i];Buf r={0};if(!u8(&r,t->kind)||!u8(&r,t->flags)||!u16(&r,t->fields)||!u32(&r,t->name)||!u32(&r,t->elem))goto bad;for(unsigned j=0;j<t->fields;j++)if(!u32(&r,t->names[j])||!u32(&r,t->types[j]))goto bad;if(r.n>UINT_MAX||!u32(&sec[2],(unsigned)r.n)||!bytes(&sec[2],r.p,r.n)){buf_free(&r);goto bad;}buf_free(&r);}
    if(!u32(&sec[3],o->ni))goto bad;for(unsigned i=0;i<o->ni;i++){OutImport *x=&o->imports[i];Buf r={0};if(!u32(&r,x->name)||!u32(&r,x->result)||!u8(&r,1)||!u8(&r,x->argc)||!u16(&r,x->flags))goto bad;for(unsigned j=0;j<x->argc;j++)if(!u32(&r,x->args[j]))goto bad;if(r.n>UINT_MAX||!u32(&sec[3],(unsigned)r.n)||!bytes(&sec[3],r.p,r.n)){buf_free(&r);goto bad;}buf_free(&r);}
    if(!u32(&sec[4],o->ng))goto bad;for(unsigned i=0;i<o->ng;i++){OutGlobal *g=&o->globals[i];Buf r={0};if(!u32(&r,g->name)||!u32(&r,g->type)||!u32(&r,g->init)||!u32(&r,g->flags)||!u32(&sec[4],(unsigned)r.n)||!bytes(&sec[4],r.p,r.n)){buf_free(&r);goto bad;}buf_free(&r);}
    if(!u32(&sec[5],o->nf))goto bad;fi=0;for(unsigned mi=0;mi<nm;mi++)for(unsigned li=0;li<mods[mi].vm.nfuncs;li++,fi++){Module *m=&mods[mi];Function *f=&m->vm.funcs[li];unsigned regs=f->argc+f->nlocals+f->max_stack;if(regs>65535)goto bad;Buf r={0};if(!u32(&r,m->strings[f->name])||!u32(&r,codeoffs[fi])||!u32(&r,codelens[fi])||!u32(&r,map_type(m,f->result))||!u16(&r,f->argc)||!u16(&r,f->nlocals+f->max_stack)||!u16(&r,f->max_stack)||!u16(&r,0))goto bad;for(unsigned j=0;j<f->argc+f->nlocals;j++)if(!u32(&r,map_type(m,f->slot_types[j])))goto bad;for(unsigned j=f->argc+f->nlocals;j<regs;j++)if(!u32(&r,FBC_T_VOID))goto bad;if(r.n>UINT_MAX||!u32(&sec[5],(unsigned)r.n)||!bytes(&sec[5],r.p,r.n)){buf_free(&r);goto bad;}buf_free(&r);}
    if(!append_section(&sec[6],&o->code))goto bad;
    /* Build source map with merged function code offsets. */
    unsigned line_count=0;for(unsigned mi=0;mi<nm;mi++)line_count+=mods[mi].vm.nlines;if(!u32(&sec[7],line_count))goto bad;fi=0;
    for(unsigned mi=0;mi<nm;mi++){Module *m=&mods[mi];for(unsigned li=0;li<m->vm.nlines;li++){Line *l=&m->vm.lines[li];unsigned base=0;for(unsigned k=0;k<mi;k++)base+=mods[k].vm.nfuncs;unsigned outoff=0;if(l->off<m->vm.sec[6].n){unsigned local=0;while(local<m->vm.nfuncs&&!(l->off>=m->vm.funcs[local].off&&l->off<m->vm.funcs[local].off+m->vm.funcs[local].len))local++;if(local<m->vm.nfuncs){size_t p=m->vm.funcs[local].off;unsigned idx=0;while(p<l->off){p+=insn_len(m->vm.sec[6].p[p]);idx++;}outoff=codeoffs[base+local]+idx*ABF_INSN_SIZE;}}if(!u32(&sec[7],outoff)||!u32(&sec[7],m->strings[l->file])||!u32(&sec[7],l->line)||!u32(&sec[7],l->col))goto bad;}}
    if(!bytes(&file,ABF_MAGIC,4)||!u16(&file,ABF_MAJOR)||!u16(&file,ABF_MINOR)||!u32(&file,0)||!u16(&file,8)||!u16(&file,0))goto bad;
    size_t dir=file.n;if(!reserve(&file,8*12))goto bad;memset(file.p+file.n,0,8*12);file.n+=8*12;
    const char *tags[8]={"STRS","CONS","TYPE","IMPT","GLOB","FUNC","CODE","LINE"};
    for(unsigned i=0;i<8;i++){if(!pad4(&file)||file.n>UINT_MAX||sec[i].n>UINT_MAX||sec[i].n>UINT_MAX-file.n)goto bad;unsigned off=(unsigned)file.n;if(!append_section(&file,&sec[i]))goto bad;memcpy(file.p+dir+i*12,tags[i],4);abf_wr32(file.p+dir+i*12+4,off);abf_wr32(file.p+dir+i*12+8,(unsigned)sec[i].n);}
    if(file.n>UINT_MAX||file.n>ABF_MAX_FILE_SIZE)goto bad;abf_wr32(file.p+8,(unsigned)file.n);
    FILE *out=fopen(path,"wb");if(!out){perror(path);goto bad;}if(fwrite(file.p,1,file.n,out)!=file.n||fclose(out)){remove(path);fail("failed writing output");goto bad;}
    printf("Wrote %s (%lu bytes, %u functions, %u constants, %u imports)\n",path,(unsigned long)file.n,o->nf,o->nc,o->ni);
    for(unsigned i=0;i<8;i++)buf_free(&sec[i]);buf_free(&file);free(codeoffs);free(codelens);return 1;
bad: for(unsigned i=0;i<8;i++)buf_free(&sec[i]);buf_free(&file);free(codeoffs);free(codelens);return 0;
}

int main(int argc,char **argv)
{
    const char *outpath=NULL;Module mods[ABF_MAX_MODULES];memset(mods,0,sizeof mods);unsigned nm=0;int after=0;
    for(int i=1;i<argc;i++){if(!strcmp(argv[i],"-o")){if(++i>=argc){fail("-o requires an output path");return 2;}outpath=argv[i];}else if(!strcmp(argv[i],"--help")||!strcmp(argv[i],"-h")){puts("fbc2abf [-o output.abf] module1.fbc [module2.fbc ...]\nLinks verified FBC v1 modules into register-based ABF v1.");return 0;}else if(argv[i][0]=='-'&&!after){fail("unknown option");return 2;}else{after=1;if(nm==ABF_MAX_MODULES){fail("too many input modules (limit 64)");return 2;}mods[nm++].path=argv[i];}}
    if(!nm){fail("no FBC input modules");return 2;}if(!outpath)outpath="a.abf";
    for(unsigned i=0;i<nm;i++){if(!load_file(&mods[i].vm,mods[i].path)||!verify_vm(&mods[i].vm)){fprintf(stderr,"fbc2abf: invalid or unverifiable FBC input: %s\n",mods[i].path);return 1;}}
    Output o={0};int ok=1;
    /* Strings and all dependent ID maps are built before linking records. */
    for(unsigned mi=0;mi<nm&&ok;mi++){Module *m=&mods[mi];VM *v=&m->vm;m->strings=(unsigned*)malloc((size_t)(v->nstrings?v->nstrings:1)*sizeof(unsigned));m->constants=(unsigned*)malloc((size_t)(v->nconstants?v->nconstants:1)*sizeof(unsigned));m->types=(unsigned*)malloc((size_t)(v->ntypes?v->ntypes:1)*sizeof(unsigned));m->imports=(unsigned*)malloc((size_t)(v->nimports?v->nimports:1)*sizeof(unsigned));m->globals=(unsigned*)malloc((size_t)(v->nglobals?v->nglobals:1)*sizeof(unsigned));m->functions=(unsigned*)malloc((size_t)(v->nfuncs?v->nfuncs:1)*sizeof(unsigned));if(!m->strings||!m->constants||!m->types||!m->imports||!m->globals||!m->functions){ok=0;break;}
        for(unsigned i=0;i<v->nstrings;i++){m->strings[i]=add_string(&o,(const unsigned char*)v->strings[i].p,v->strings[i].n);if(m->strings[i]==UINT_MAX){ok=0;break;}}
        for(unsigned i=0;i<v->ntypes&&ok;i++){if(!grow((void**)&o.types,&o.ct,o.nt+1,sizeof *o.types)){ok=0;break;}m->types[i]=0x100+o.nt++;}
    }
    for(unsigned mi=0;mi<nm&&ok;mi++){Module *m=&mods[mi];VM *v=&m->vm;
        for(unsigned i=0;i<v->ntypes;i++){TypeInfo *t=&v->types[i];OutType *x=&o.types[m->types[i]-0x100];x->kind=t->kind;x->flags=t->flags;x->fields=t->fields;x->name=map_string(&o,m,t->name);x->elem=map_type(m,t->elem);if(t->fields){x->names=(unsigned*)malloc((size_t)t->fields*sizeof(unsigned));x->types=(unsigned*)malloc((size_t)t->fields*sizeof(unsigned));if(!x->names||!x->types){ok=0;break;}for(unsigned j=0;j<t->fields;j++){x->names[j]=map_string(&o,m,t->field_names[j]);x->types[j]=map_type(m,t->field_types[j]);}}}
        for(unsigned i=0;i<v->nconstants&&ok;i++){Constant *c=&v->constants[i];unsigned char data[8]={0};if(c->len)memcpy(data,c->data,c->len);if(c->kind==6)abf_wr32(data,m->strings[rd32(c->data)]);m->constants[i]=add_constant(&o,c->kind,c->flags,data,c->len);if(m->constants[i]==UINT_MAX)ok=0;}
        for(unsigned i=0;i<v->nimports&&ok;i++){Import *im=&v->imports[i];unsigned *args=im->argc?(unsigned*)malloc((size_t)im->argc*sizeof(unsigned)):NULL;if(im->argc&&!args){ok=0;break;}for(unsigned j=0;j<im->argc;j++)args[j]=map_type(m,im->args[j]);unsigned id=add_import(&o,m->strings[im->name],map_type(m,im->result),im->argc,args);free(args);if(id==UINT_MAX)ok=0;else m->imports[i]=id;}
        for(unsigned i=0;i<v->nglobals&&ok;i++){Global *g=&v->globals[i];if(!grow((void**)&o.globals,&o.cg,o.ng+1,sizeof *o.globals)){ok=0;break;}m->globals[i]=o.ng;o.globals[o.ng++]=(OutGlobal){m->strings[g->name],map_type(m,g->type),g->init==FBC_NO_INDEX?FBC_NO_INDEX:m->constants[g->init],g->flags};}
        for(unsigned i=0;i<v->nfuncs&&ok;i++){for(unsigned j=0;j<o.nf;j++){Module *q=&mods[o.function_module[j]];Function *f=&q->vm.funcs[o.function_local[j]];if(!strcmp(vstr(&q->vm,f->name),vstr(v,v->funcs[i].name))){fprintf(stderr,"fbc2abf: duplicate function symbol '%s'\n",vstr(v,v->funcs[i].name));ok=0;break;}}if(!ok)break;if(!grow((void**)&o.function_module,&o.cf,o.nf+1,sizeof(unsigned))){ok=0;break;}unsigned *locals=(unsigned*)realloc(o.function_local,(size_t)(o.nf+1)*sizeof(unsigned));if(!locals){ok=0;break;}o.function_local=locals;m->functions[i]=o.nf;o.function_module[o.nf]=mi;o.function_local[o.nf]=i;o.nf++;}
    }
    for(unsigned mi=0;mi<nm&&ok;mi++)for(unsigned fi=0;fi<mods[mi].vm.nfuncs;fi++){if(!translate_function(&o,mods,nm,mi,fi,mods[mi].functions[fi])){fprintf(stderr,"fbc2abf: cannot lower function %s in %s (invalid stack map or register limit)\n",vstr(&mods[mi].vm,mods[mi].vm.funcs[fi].name),mods[mi].path);ok=0;break;}}
    if(ok&&!prune_unused_imports(&o)){fail("could not compact resolved imports");ok=0;}
    if(ok)ok=build_output(&o,mods,nm,outpath);if(!ok)fail("conversion failed");
    for(unsigned i=0;i<nm;i++){cleanup(&mods[i].vm);free(mods[i].strings);free(mods[i].constants);free(mods[i].types);free(mods[i].imports);free(mods[i].globals);free(mods[i].functions);}
    for(unsigned i=0;i<o.ns;i++)free((void*)o.strings[i].p);for(unsigned i=0;i<o.ni;i++)free(o.imports[i].args);for(unsigned i=0;i<o.nt;i++){free(o.types[i].names);free(o.types[i].types);}free(o.strings);free(o.constants);free(o.types);free(o.imports);free(o.globals);free(o.function_module);free(o.function_local);buf_free(&o.code);buf_free(&o.lines);
    return ok?0:1;
}
