/* MerlinOS ABF v1 runtime. It validates register bytecode, lowers it to the
 * canonical FBC VM instruction stream, then executes with the shared verifier
 * and checked Falcon VM object/runtime implementation. */
#ifndef ABF_RUNTIME_EMBED
#define main fbc_reference_main
#include "../flvm/flvm.c"
#undef main
#endif
#include "abf.h"
#ifdef MERLINOS
#include "merlin.h"
#endif

typedef struct { unsigned char *p; size_t n,cap; } ABuf;
typedef struct { size_t at; unsigned target; } BranchFix;
static int grow_buf(ABuf *b,size_t add)
{
    if(add>SIZE_MAX-b->n)return 0;size_t need=b->n+add;if(need<=b->cap)return 1;
    size_t cap=b->cap?b->cap:256;while(cap<need){if(cap>SIZE_MAX/2){cap=need;break;}cap*=2;}
    unsigned char *p=(unsigned char*)realloc(b->p,cap);if(!p)return 0;b->p=p;b->cap=cap;return 1;
}
static int put(ABuf *b,const void *p,size_t n){if(!grow_buf(b,n))return 0;if(n)memcpy(b->p+b->n,p,n);b->n+=n;return 1;}
static int put8(ABuf *b,unsigned x){unsigned char q=(unsigned char)x;return put(b,&q,1);}
static int put16(ABuf *b,unsigned x){unsigned char q[2];abf_wr16(q,(uint16_t)x);return put(b,q,2);}
static int put32(ABuf *b,unsigned x){unsigned char q[4];abf_wr32(q,(uint32_t)x);return put(b,q,4);}
static int fbc_simple(ABuf *b,unsigned op){return put8(b,op);}
static int fbc_u16(ABuf *b,unsigned op,unsigned x){return put8(b,op)&&put16(b,x);}
static int fbc_u32(ABuf *b,unsigned op,unsigned x){return put8(b,op)&&put32(b,x);}
static int fbc_branch(ABuf *b,unsigned op,size_t *field)
{if(!put8(b,op))return 0;*field=b->n;if(!put32(b,0))return 0;return 1;}
static int valid_abf_opcode(unsigned op)
{
    return op==ABF_NOP||op==ABF_LOAD_CONST||op==ABF_LOAD_NULL||op==ABF_MOVE||
      op==ABF_LOAD_GLOBAL||op==ABF_STORE_GLOBAL||op==ABF_JMP||op==ABF_JMP_IF_FALSE||op==ABF_JMP_IF_TRUE||
      op==ABF_CALL||op==ABF_CALL_IMPORT||op==ABF_RET||op==ABF_RET_VOID||op==ABF_STR_CONCAT||op==ABF_STR_EQ||op==ABF_STR_LEN||
      op==ABF_NEW_ARRAY||op==ABF_ARRAY_GET||op==ABF_ARRAY_SET||op==ABF_ARRAY_LEN||op==ABF_NEW_STRUCT||op==ABF_FIELD_GET||op==ABF_FIELD_SET||
      (op>=ABF_I32_ADD&&op<=ABF_I32_GE)||(op>=ABF_I64_ADD&&op<=ABF_I64_GE)||
      (op>=ABF_F32_ADD&&op<=ABF_F32_GE)||(op>=ABF_F64_ADD&&op<=ABF_F64_GE)||
      (op>=ABF_I32_TO_I64&&op<=ABF_F64_TO_I32)||(op>=ABF_I32_AND&&op<=ABF_I32_SHR)||
      (op>=ABF_I64_AND&&op<=ABF_I64_SHR)||(op>=ABF_I64_TO_F32&&op<=ABF_BOOLIFY);
}
static int validate_register_code(VM *v)
{
    Slice *code=&v->sec[6];if(code->n%ABF_INSN_SIZE)return 0;
    for(unsigned fi=0;fi<v->nfuncs;fi++){
        Function *f=&v->funcs[fi];if((f->off%ABF_INSN_SIZE)||(f->len%ABF_INSN_SIZE))return 0;
        if(f->off>code->n||f->len>code->n-f->off)return 0;
        for(unsigned prior=0;prior<fi;prior++){
            Function *q=&v->funcs[prior];
            if(f->off<q->off+q->len&&q->off<f->off+f->len)return 0;
        }
        unsigned regs=f->argc+f->nlocals;if(regs>65535)return 0;
        for(size_t p=f->off;p<f->off+f->len;p+=ABF_INSN_SIZE){const unsigned char *q=code->p+p;unsigned op=q[0],flags=q[1],dst=abf_rd16(q+2),a=abf_rd16(q+4),b=abf_rd16(q+6),c=abf_rd16(q+8),aux=abf_rd16(q+10),imm=abf_rd32(q+12);if(flags||!valid_abf_opcode(op))return 0;
            if(op==ABF_LOAD_CONST){if(dst>=regs||imm>=v->nconstants)return 0;}
            else if(op==ABF_LOAD_NULL){if(dst>=regs)return 0;}
            else if(op==ABF_MOVE){if(dst>=regs||a>=regs)return 0;}
            else if(op==ABF_LOAD_GLOBAL){if(dst>=regs||imm>=v->nglobals)return 0;}
            else if(op==ABF_STORE_GLOBAL){if(a>=regs||imm>=v->nglobals)return 0;}
            else if(op==ABF_JMP||op==ABF_JMP_IF_FALSE||op==ABF_JMP_IF_TRUE){if((op!=ABF_JMP&&a>=regs)||imm>=f->len/ABF_INSN_SIZE)return 0;}
            else if(op==ABF_CALL||op==ABF_CALL_IMPORT){unsigned total=op==ABF_CALL?v->nfuncs:v->nimports;if(imm>=total||aux>255)return 0;if(dst!=ABF_NO_REG&&dst>=regs)return 0;if(aux&&(a>=regs||aux>regs-a))return 0;if(op==ABF_CALL&&aux!=v->funcs[imm].argc)return 0;if(op==ABF_CALL_IMPORT&&aux!=v->imports[imm].argc)return 0;}
            else if(op==ABF_RET){if(a>=regs)return 0;}
            else if(op==ABF_NEW_ARRAY){if(dst>=regs||imm>UINT_MAX||!valid_type(v,imm)||type_kind(v,imm)!=FBC_T_ARRAY||aux>regs|| (aux&&(a>=regs||aux>regs-a)))return 0;}
            else if(op==ABF_ARRAY_GET){if(dst>=regs||a>=regs||b>=regs)return 0;}
            else if(op==ABF_ARRAY_SET){if(a>=regs||b>=regs||c>=regs)return 0;}
            else if(op==ABF_NEW_STRUCT){if(dst>=regs||!valid_type(v,imm)||type_kind(v,imm)!=FBC_T_STRUCT)return 0;}
            else if(op==ABF_FIELD_GET){TypeInfo *t=type_info(v,imm);if(dst>=regs||a>=regs||!t||t->kind!=FBC_T_STRUCT||aux>=t->fields)return 0;}
            else if(op==ABF_FIELD_SET){TypeInfo *t=type_info(v,imm);if(a>=regs||b>=regs||!t||t->kind!=FBC_T_STRUCT||aux>=t->fields)return 0;}
            else if(op==ABF_STR_LEN||op==ABF_ARRAY_LEN||op==ABF_I32_NEG||op==ABF_I64_NEG||op==ABF_F32_NEG||op==ABF_F64_NEG||op==ABF_BIT_NOT||op==ABF_BOOL_NOT||op==ABF_BOOLIFY||
                    (op>=ABF_I32_TO_I64&&op<=ABF_F64_TO_I32)||(op>=ABF_I64_TO_F32&&op<=ABF_F64_TO_I64)){if(dst>=regs||a>=regs)return 0;}
            else if((op>=ABF_I32_ADD&&op<=ABF_I32_GE)||(op>=ABF_I64_ADD&&op<=ABF_I64_GE)||
                    (op>=ABF_F32_ADD&&op<=ABF_F32_GE)||(op>=ABF_F64_ADD&&op<=ABF_F64_GE)||
                    (op>=ABF_I32_AND&&op<=ABF_I32_SHR)||(op>=ABF_I64_AND&&op<=ABF_I64_SHR)||op==ABF_STR_CONCAT||op==ABF_STR_EQ){if(dst>=regs||a>=regs||b>=regs)return 0;}
        }
    }
    for(unsigned li=0;li<v->nlines;li++){
        Line *line=&v->lines[li];
        if(line->off%ABF_INSN_SIZE||line->off>=code->n)return 0;
    }
    return 1;
}
static int lower_function(VM *v,unsigned fi,ABuf *out, unsigned *new_off,unsigned *new_len,unsigned *max_stack)
{
    Function *f=&v->funcs[fi];Slice src=v->sec[6];unsigned source_off=f->off,source_len=f->len;size_t count=source_len/ABF_INSN_SIZE;size_t *starts=(size_t*)calloc(count+1,sizeof(size_t));BranchFix *fix=(BranchFix*)calloc(count?count:1,sizeof *fix);if(!starts||!fix){free(starts);free(fix);return 0;}unsigned nfix=0,peak=0;size_t start=out->n;*new_off=(unsigned)start;
    for(size_t ix=0;ix<count;ix++){
        starts[ix]=out->n;const unsigned char *q=src.p+source_off+ix*ABF_INSN_SIZE;unsigned op=q[0],dst=abf_rd16(q+2),a=abf_rd16(q+4),b=abf_rd16(q+6),c=abf_rd16(q+8),aux=abf_rd16(q+10),imm=abf_rd32(q+12);size_t field=0;
#define LOAD(r) fbc_u16(out,FBC_LOAD_LOCAL,(r))
#define STORE(r) fbc_u16(out,FBC_STORE_LOCAL,(r))
        if(op==ABF_NOP){if(!fbc_simple(out,FBC_NOP))goto bad;}
        else if(op==ABF_LOAD_CONST){if(!fbc_u32(out,FBC_PUSH_CONST,imm)||!STORE(dst))goto bad;peak=peak<1?1:peak;}
        else if(op==ABF_LOAD_NULL){if(!fbc_simple(out,FBC_PUSH_NULL)||!STORE(dst))goto bad;peak=peak<1?1:peak;}
        else if(op==ABF_MOVE){if(!LOAD(a)||!STORE(dst))goto bad;peak=peak<1?1:peak;}
        else if(op==ABF_LOAD_GLOBAL){if(!fbc_u32(out,FBC_LOAD_GLOBAL,imm)||!STORE(dst))goto bad;peak=peak<1?1:peak;}
        else if(op==ABF_STORE_GLOBAL){if(!LOAD(a)||!fbc_u32(out,FBC_STORE_GLOBAL,imm))goto bad;peak=peak<1?1:peak;}
        else if(op==ABF_JMP){if(!fbc_branch(out,FBC_JMP,&field))goto bad;fix[nfix++]=(BranchFix){field,imm};}
        else if(op==ABF_JMP_IF_FALSE||op==ABF_JMP_IF_TRUE){if(!LOAD(a)||!fbc_branch(out,op==ABF_JMP_IF_FALSE?FBC_JMP_IF_FALSE:FBC_JMP_IF_TRUE,&field))goto bad;fix[nfix++]=(BranchFix){field,imm};peak=peak<1?1:peak;}
        else if(op==ABF_CALL||op==ABF_CALL_IMPORT){for(unsigned j=0;j<aux;j++)if(!LOAD(a+j))goto bad;if(op==ABF_CALL){if(!put8(out,FBC_CALL)||!put32(out,imm)||!put8(out,aux))goto bad;}else{if(!put8(out,FBC_CALL_IMPORT)||!put32(out,imm)||!put8(out,aux))goto bad;}if(dst!=ABF_NO_REG&&!STORE(dst))goto bad;if(peak<aux)peak=aux;}
        else if(op==ABF_RET){if(!LOAD(a)||!fbc_simple(out,FBC_RET))goto bad;peak=peak<1?1:peak;}
        else if(op==ABF_RET_VOID){if(!fbc_simple(out,FBC_RET_VOID))goto bad;}
        else if(op==ABF_NEW_ARRAY){for(unsigned j=0;j<aux;j++)if(!LOAD(a+j))goto bad;if(!put8(out,FBC_NEW_ARRAY)||!put32(out,imm)||!put16(out,aux)||!STORE(dst))goto bad;if(peak<aux)peak=aux;}
        else if(op==ABF_ARRAY_GET){if(!LOAD(a)||!LOAD(b)||!fbc_simple(out,FBC_ARRAY_GET)||!STORE(dst))goto bad;peak=peak<2?2:peak;}
        else if(op==ABF_ARRAY_SET){if(!LOAD(a)||!LOAD(b)||!LOAD(c)||!fbc_simple(out,FBC_ARRAY_SET))goto bad;peak=peak<3?3:peak;}
        else if(op==ABF_ARRAY_LEN||op==ABF_STR_LEN){if(!LOAD(a)||!fbc_simple(out,op==ABF_ARRAY_LEN?FBC_ARRAY_LEN:FBC_STR_LEN)||!STORE(dst))goto bad;peak=peak<1?1:peak;}
        else if(op==ABF_NEW_STRUCT){if(!fbc_u32(out,FBC_NEW_STRUCT,imm)||!STORE(dst))goto bad;peak=peak<1?1:peak;}
        else if(op==ABF_FIELD_GET){if(!LOAD(a)||!put8(out,FBC_FIELD_GET)||!put32(out,imm)||!put16(out,aux)||!STORE(dst))goto bad;peak=peak<1?1:peak;}
        else if(op==ABF_FIELD_SET){if(!LOAD(a)||!LOAD(b)||!put8(out,FBC_FIELD_SET)||!put32(out,imm)||!put16(out,aux))goto bad;peak=peak<2?2:peak;}
        else if(op==ABF_STR_CONCAT||op==ABF_STR_EQ||((op>=ABF_I32_ADD&&op<=ABF_I32_GE)&&op!=ABF_I32_NEG)||
                ((op>=ABF_I64_ADD&&op<=ABF_I64_GE)&&op!=ABF_I64_NEG)||
                ((op>=ABF_F32_ADD&&op<=ABF_F32_GE)&&op!=ABF_F32_NEG)||
                ((op>=ABF_F64_ADD&&op<=ABF_F64_GE)&&op!=ABF_F64_NEG)||
                (op>=ABF_I32_AND&&op<=ABF_I32_SHR)||(op>=ABF_I64_AND&&op<=ABF_I64_SHR)){
            if(!LOAD(a)||!LOAD(b)||!fbc_simple(out,op)||!STORE(dst))goto bad;peak=peak<2?2:peak;
        }
        else if(op==ABF_I32_NEG||op==ABF_I64_NEG||op==ABF_F32_NEG||op==ABF_F64_NEG||op==ABF_BIT_NOT||op==ABF_BOOL_NOT||op==ABF_BOOLIFY||
                (op>=ABF_I32_TO_I64&&op<=ABF_F64_TO_I32)||(op>=ABF_I64_TO_F32&&op<=ABF_F64_TO_I64)){
            if(!LOAD(a)||!fbc_simple(out,op)||!STORE(dst))goto bad;peak=peak<1?1:peak;
        }
        else if(op==ABF_TRAP){if(!fbc_simple(out,FBC_TRAP))goto bad;}
        else goto bad;
#undef LOAD
#undef STORE
    }
    starts[count]=out->n;
    for(unsigned i=0;i<nfix;i++){if(fix[i].target>=count)goto bad;int64_t delta=(int64_t)starts[fix[i].target]-(int64_t)(fix[i].at+4);if(delta<INT32_MIN||delta>INT32_MAX)goto bad;abf_wr32(out->p+fix[i].at,(uint32_t)(int32_t)delta);}
    *new_len=(unsigned)(out->n-start);if(peak<1)peak=1;*max_stack=peak;free(starts);free(fix);return 1;
bad:free(starts);free(fix);return 0;
}
static int load_abf(VM *v,const char *path)
{
    FILE *in=fopen(path,"rb");if(!in){fprintf(stderr,"abfrt: cannot open '%s'\n",path);return 0;}
    if(fseek(in,0,SEEK_END)||ftell(in)<16){fclose(in);fprintf(stderr,"abfrt: invalid ABF file size\n");return 0;}
    long n=ftell(in);if(n<0||(unsigned long)n>ABF_MAX_FILE_SIZE){fclose(in);fprintf(stderr,"abfrt: ABF exceeds size limit\n");return 0;}rewind(in);
    v->bytes=(unsigned char*)malloc((size_t)n);if(!v->bytes){fclose(in);return 0;}v->size=(size_t)n;
    if(fread(v->bytes,1,v->size,in)!=v->size){fclose(in);fprintf(stderr,"abfrt: truncated ABF file\n");return 0;}fclose(in);
    if(memcmp(v->bytes,ABF_MAGIC,4)||rd16(v->bytes+4)!=ABF_MAJOR||rd16(v->bytes+6)>ABF_MINOR||rd32(v->bytes+8)!=v->size||rd16(v->bytes+14)!=0){fprintf(stderr,"abfrt: invalid or unsupported ABF header\n");return 0;}
    unsigned ns=rd16(v->bytes+12);size_t dir=ABF_HEADER_SIZE+(size_t)ns*ABF_DIRECTORY_ENTRY_SIZE;if(ns>FBC_MAX_SECTIONS||dir>v->size){fprintf(stderr,"abfrt: invalid section directory\n");return 0;}
    for(unsigned i=0;i<ns;i++){const unsigned char *e=v->bytes+ABF_HEADER_SIZE+i*ABF_DIRECTORY_ENTRY_SIZE;unsigned off=rd32(e+4),len=rd32(e+8);if((off&3)||off<dir||off>v->size||len>v->size-off){fprintf(stderr,"abfrt: section outside file or misaligned\n");return 0;}for(unsigned j=0;j<i;j++){const unsigned char *q=v->bytes+ABF_HEADER_SIZE+j*ABF_DIRECTORY_ENTRY_SIZE;unsigned qo=rd32(q+4),ql=rd32(q+8);if(off<qo+ql&&qo<off+len){fprintf(stderr,"abfrt: overlapping sections\n");return 0;}}if(!parse_section(v,e,off,len)){fprintf(stderr,"abfrt: duplicate section\n");return 0;}}
    if(v->sec_seen!=0xff||!load_strings(v)||!load_constants(v)||!load_types(v)||!load_imports(v)||!load_globals(v)||!load_functions(v)||!load_lines(v)){fprintf(stderr,"abfrt: malformed ABF metadata section\n");return 0;}
    if(!validate_register_code(v)){fprintf(stderr,"abfrt: register bytecode verification failed\n");return 0;}
    ABuf lowered={0};unsigned *old_off=(unsigned*)calloc(v->nfuncs?v->nfuncs:1,sizeof(unsigned));unsigned *old_len=(unsigned*)calloc(v->nfuncs?v->nfuncs:1,sizeof(unsigned));unsigned *peaks=(unsigned*)calloc(v->nfuncs?v->nfuncs:1,sizeof(unsigned));if(!old_off||!old_len||!peaks){free(old_off);free(old_len);free(peaks);return 0;}
    for(unsigned fi=0;fi<v->nfuncs;fi++){Function *f=&v->funcs[fi];unsigned old=f->off,olen=f->len;old_off[fi]=old;old_len[fi]=olen;if(!lower_function(v,fi,&lowered,&f->off,&f->len,&peaks[fi])){fprintf(stderr,"abfrt: cannot lower function %s\n",vstr(v,f->name));free(old_off);free(old_len);free(peaks);free(lowered.p);return 0;}f->max_stack=peaks[fi];}
    /* ABF line entries point at fixed instructions; map them to lowered FBC. */
    for(unsigned li=0;li<v->nlines;li++){Line *l=&v->lines[li];for(unsigned fi=0;fi<v->nfuncs;fi++){if(l->off>=old_off[fi]&&l->off<old_off[fi]+old_len[fi]){unsigned instr=(l->off-old_off[fi])/ABF_INSN_SIZE;ABuf prefix={0};unsigned newoff=0,newlen=0,pk=0;Function saved=v->funcs[fi];v->funcs[fi].off=old_off[fi];v->funcs[fi].len=old_len[fi];/* Recompute the translated offset deterministically. */if(lower_function(v,fi,&prefix,&newoff,&newlen,&pk)){size_t at=0;for(unsigned k=0;k<instr&&at<prefix.n;k++){unsigned op=prefix.p[at];at+=insn_len(op);}l->off=old_off[fi]+(unsigned)at;}v->funcs[fi]=saved;free(prefix.p);break;}}}
    v->sec[6].p=lowered.p;v->sec[6].n=lowered.n;free(old_off);free(old_len);free(peaks);
    if(!verify_vm(v)){fprintf(stderr,"abfrt: lowered program failed FBC safety verification\n");return 0;}
    return 1;
}
#ifdef MERLINOS
static uint32_t abf_source_hash(const char *path)
{FILE *f=fopen(path,"rb");if(!f)return 0;uint32_t h=2166136261u;const unsigned char *abi=(const unsigned char*)ABF_AOT_CACHE_ABI;for(size_t i=0;i<sizeof(ABF_AOT_CACHE_ABI)-1;i++){h^=abi[i];h*=16777619u;}unsigned char b[4096];size_t n;while((n=fread(b,1,sizeof b,f))!=0)for(size_t i=0;i<n;i++){h^=b[i];h*=16777619u;}fclose(f);return h;}
static int abf_cache_paths(const char *input,char *image,size_t image_cap,char *stamp,size_t stamp_cap)
{const char *base=input;for(const char *p=input;*p;p++)if(*p=='/'||*p=='\\')base=p+1;if(!*base)return 0;int n=snprintf(image,image_cap,"/var/cache/aot/%s.xf",base);if(n<=0||(size_t)n>=image_cap)return 0;size_t len=(size_t)n;if(len<3||strcmp(image+len-3,".xf")||len-3+2>=stamp_cap)return 0;memcpy(stamp,image,len-3);stamp[len-3]='.';stamp[len-2]='h';stamp[len-1]=0;return 1;}
static int abf_cached_image_matches(const char *input,const char *image,const char *stamp)
{uint32_t hash=abf_source_hash(input);if(!hash||merlin_fs_type(image)!=1||merlin_fs_type(stamp)!=1)return 0;FILE *f=fopen(stamp,"rb");if(!f)return 0;char text[32];size_t n=fread(text,1,sizeof text-1,f);fclose(f);text[n]=0;unsigned long old=0;return sscanf(text,"%lx",&old)==1&&(uint32_t)old==hash;}
static int try_aot(const char *input,int *status)
{
    char image[160],stamp[180];if(!abf_cache_paths(input,image,sizeof image,stamp,sizeof stamp))return 0;
    if(abf_cached_image_matches(input,image,stamp)){int pid=merlin_spawn_waitable(image,0);return pid>0&&merlin_waitpid(pid,status)>0;}
    int compiler=merlin_fs_type("/bin/acabfp.xf");if(compiler!=1)return 0;
    int pid=merlin_spawn_waitable("/bin/acabfp.xf",input);if(pid<=0)return 0;int child_status=0;if(merlin_waitpid(pid,&child_status)<=0)return 0;
    if(abf_cached_image_matches(input,image,stamp)){*status=child_status;return 1;}
    return 0;
}
#endif
#ifndef ABF_RUNTIME_EMBED
int main(int argc,char **argv)
{
    const char *path=NULL;int dump=0;for(int i=1;i<argc;i++){if(!strcmp(argv[i],"--help")||!strcmp(argv[i],"-h")){puts("ABF register runtime\nusage: abfrt [--disassemble] program.abf");return 0;}if(!strcmp(argv[i],"--disassemble")){dump=1;continue;}if(argv[i][0]=='-'||path){fprintf(stderr,"abfrt: expected one .abf file\n");return 2;}path=argv[i];}
    if(!path){
#ifdef MERLINOS
        puts("abfrt: ABF runtime service ready");for(;;)merlin_sleep_ms(1000);
#else
        fputs("usage: abfrt program.abf\n",stderr);return 2;
#endif
    }
    VM v={0};if(dump){if(!load_abf(&v,path)){cleanup(&v);return 1;}disassemble(&v);cleanup(&v);return 0;}
#ifdef MERLINOS
    int native_status=0;if(try_aot(path,&native_status))return native_status;
#endif
    if(!load_abf(&v,path)){cleanup(&v);return 1;}for(unsigned i=0;i<v.nglobals;i++){Global *g=&v.globals[i];v.global_values[i]=g->init==FBC_NO_INDEX?zero_value(&v,g->type):const_value(&v,g->init);v.global_values[i].type=g->type;}
    int id=find_func(&v,"main");if(id<0){fputs("abfrt: no main() function in ABF image\n",stderr);cleanup(&v);return 1;}
    int hasret=0;Value result=run_func(&v,(unsigned)id,NULL,0,&hasret);if(v.error[0]){show_error(&v);cleanup(&v);return 1;}int status=hasret&&type_kind(&v,result.type)==FBC_T_I32?(unsigned char)result.bits:0;cleanup(&v);return status;
}
#endif
