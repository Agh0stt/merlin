/* Falcon bytecode VM (FBC v1). The loader validates the complete container,
 * table records, instruction boundaries and branch targets before execution. */
#include "fbc.h"
#ifdef MERLINOS
#include "merlin.h"
#endif
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef MERLINOS
#include <errno.h>
#include <time.h>
#include <unistd.h>
#endif

#ifdef MERLINOS
/* The Merlin C library deliberately exposes a small freestanding stdio API.
   Keep FBC input portable by implementing the one POSIX convenience routine
   used by the reference VM in terms of getchar(). */
static long fbc_getline(char **line, size_t *capacity)
{
    size_t used = 0;
    int ch;
    if (!line || !capacity) { return -1; }
    if (!*line || *capacity == 0) {
        size_t initial = 128;
        char *fresh = (char *)malloc(initial);
        if (!fresh) { return -1; }
        *line = fresh;
        *capacity = initial;
    }
    while ((ch = getchar()) != EOF) {
        if (used + 1 >= *capacity) {
            size_t next = *capacity > 16384 ? 32768 : *capacity * 2;
            char *fresh;
            if (next <= *capacity || next > 32768) { return -1; }
            fresh = (char *)realloc(*line, next);
            if (!fresh) { return -1; }
            *line = fresh;
            *capacity = next;
        }
        (*line)[used++] = (char)ch;
        if (ch == '\n') { break; }
    }
    if (used == 0 && ch == EOF) { return -1; }
    (*line)[used] = '\0';
    return (long)used;
}

static uint64_t fbc_read_tsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}
#endif

typedef struct { const unsigned char *p; size_t n; } Slice;
typedef struct { const unsigned char *p; size_t n,at; } Cur;
typedef struct { char *p; size_t n; } VString;
typedef struct { uint64_t bits; uint32_t type; } Value;
typedef struct { unsigned kind,type; size_t n; union { VString str; Value *items; } u; } Object;
typedef struct { unsigned kind,flags; unsigned char data[8]; unsigned short len; } Constant;
typedef struct { unsigned kind,flags,fields,name,elem; unsigned *field_names,*field_types; } TypeInfo;
typedef struct { unsigned name,type,init,flags; } Global;
typedef struct { unsigned name,off,len,result,argc,nlocals,max_stack,flags; unsigned *slot_types; } Function;
typedef struct { unsigned name,result,argc,flags; unsigned *args; } Import;
typedef struct { unsigned off,file,line,col; } Line;
typedef struct {
    unsigned char *bytes; size_t size; Slice sec[8]; unsigned sec_seen;
    VString *strings; unsigned nstrings; Constant *constants; unsigned nconstants;
    TypeInfo *types; unsigned ntypes; Import *imports; unsigned nimports;
    Global *globals; unsigned nglobals; Function *funcs; unsigned nfuncs;
    Line *lines; unsigned nlines; Value *global_values,*const_values; unsigned char *const_ready;
    Object **objects; size_t nobjects,cobjects;
    unsigned char *guest_memory; size_t guest_memory_size,guest_memory_used;
    char error[512]; unsigned error_func,error_pc,depth;
} VM;

#define VM_GUEST_BASE UINT32_C(0x10000000)
#define VM_GUEST_MEMORY_SIZE (64u * 1024u * 1024u)

static uint16_t rd16(const unsigned char *p){return (uint16_t)p[0]|(uint16_t)p[1]<<8;}
static uint32_t rd32(const unsigned char *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint64_t rd64(const unsigned char *p){return (uint64_t)rd32(p)|(uint64_t)rd32(p+4)<<32;}
static int take(Cur *c,size_t n,const unsigned char **p){if(n>c->n-c->at)return 0;*p=c->p+c->at;c->at+=n;return 1;}
static int cu8(Cur *c,unsigned *v){const unsigned char *p;if(!take(c,1,&p))return 0;*v=p[0];return 1;}
static int cu16(Cur *c,unsigned *v){const unsigned char *p;if(!take(c,2,&p))return 0;*v=rd16(p);return 1;}
static int cu32(Cur *c,unsigned *v){const unsigned char *p;if(!take(c,4,&p))return 0;*v=rd32(p);return 1;}
static void vm_error(VM *v,unsigned fi,unsigned pc,const char *msg){if(v->error[0])return;snprintf(v->error,sizeof v->error,"%s",msg);v->error_func=fi;v->error_pc=pc;}
static const char *vstr(VM *v,unsigned id){return id<v->nstrings?v->strings[id].p:"<bad-string-id>";}
static int valid_type(VM *v,unsigned id){return id<=FBC_T_NULL||(id>=0x100&&id-0x100<v->ntypes);}
static TypeInfo *type_info(VM *v,unsigned id){return id>=0x100&&id-0x100<v->ntypes?&v->types[id-0x100]:NULL;}
static unsigned type_kind(VM *v,unsigned id){if(id<=FBC_T_NULL)return id;TypeInfo *t=type_info(v,id);return t?t->kind:UINT_MAX;}
static Value val(uint64_t bits,unsigned type){Value x={bits,type};return x;}
static Value zero_value(VM *v,unsigned t){unsigned k=type_kind(v,t);if(k==FBC_T_F32)return val(0,FBC_T_F32);if(k==FBC_T_F64)return val(0,FBC_T_F64);if(k==FBC_T_BOOL)return val(0,FBC_T_BOOL);return val(0,t);}
static Object *object(VM *v,uint64_t ref,unsigned kind){if(!ref||ref>v->nobjects)return NULL;Object *o=v->objects[ref-1];return o&&(!kind||o->kind==kind)?o:NULL;}
enum { OBJ_STRING=1,OBJ_ARRAY=2,OBJ_STRUCT=3 };
static void object_destroy(Object *o){if(!o)return;if(o->kind==OBJ_STRING)free(o->u.str.p);else free(o->u.items);free(o);}
static uint64_t new_object(VM *v,Object *o){if(v->nobjects>=UINT32_MAX-1){object_destroy(o);vm_error(v,0,0,"VM object reference limit exceeded");return 0;}if(v->nobjects==v->cobjects){size_t nc=v->cobjects?v->cobjects*2:128;if(nc<v->cobjects||nc>SIZE_MAX/sizeof *v->objects){object_destroy(o);vm_error(v,0,0,"VM object table is too large");return 0;}Object **p=realloc(v->objects,nc*sizeof *p);if(!p){object_destroy(o);vm_error(v,0,0,"out of memory growing VM object table");return 0;}v->objects=p;v->cobjects=nc;}v->objects[v->nobjects++]=o;return v->nobjects;}
static uint64_t new_string(VM *v,const void *bytes,size_t n){if(n==SIZE_MAX){vm_error(v,0,0,"VM string length overflow");return 0;}Object *o=calloc(1,sizeof *o);if(!o){vm_error(v,0,0,"out of memory allocating VM string");return 0;}o->kind=OBJ_STRING;o->type=FBC_T_STR;o->u.str.p=malloc(n+1);if(!o->u.str.p){free(o);vm_error(v,0,0,"out of memory allocating VM string data");return 0;}if(n)memcpy(o->u.str.p,bytes,n);o->u.str.p[n]=0;o->u.str.n=n;return new_object(v,o);}
static int string_value(VM *v,Value x,VString *s){if(x.type==FBC_T_NULL||!x.bits){s->p="";s->n=0;return 1;}Object *o=object(v,x.bits,OBJ_STRING);if(!o)return 0;*s=o->u.str;return 1;}
static int value_truth(VM *v,Value x){switch(type_kind(v,x.type)){case FBC_T_F32:{uint32_t u=(uint32_t)x.bits;float f;memcpy(&f,&u,4);return f!=0.0f;}case FBC_T_F64:{double d;memcpy(&d,&x.bits,8);return d!=0.0;}case FBC_T_STR:case FBC_T_ARRAY:case FBC_T_STRUCT:case FBC_T_PTR:return x.bits!=0;default:return x.bits!=0;}}
static void print_value(VM *v,Value x){unsigned k=type_kind(v,x.type);if(k==FBC_T_STR){VString s;if(string_value(v,x,&s))fwrite(s.p,1,s.n,stdout);else fputs("<invalid-string>",stdout);}else if(k==FBC_T_NULL)fputs("null",stdout);else if(k==FBC_T_BOOL)fputs(x.bits?"1":"0",stdout);else if(k==FBC_T_I64)printf("%" PRId64,(int64_t)x.bits);else if(k==FBC_T_F32){uint32_t u=(uint32_t)x.bits;float f;memcpy(&f,&u,4);printf("%.6f",(double)f);}else if(k==FBC_T_F64){double d;memcpy(&d,&x.bits,8);printf("%.6f",d);}else if(k==FBC_T_ARRAY)printf("<array:%" PRIu64 ">",x.bits);else if(k==FBC_T_STRUCT)printf("<struct:%" PRIu64 ">",x.bits);else printf("%" PRId32,(int32_t)x.bits);}
static int parse_section(VM *v,const unsigned char *tag,unsigned off,unsigned len){
    Slice *s=NULL;if(!memcmp(tag,"STRS",4))s=&v->sec[0];else if(!memcmp(tag,"CONS",4))s=&v->sec[1];else if(!memcmp(tag,"TYPE",4))s=&v->sec[2];else if(!memcmp(tag,"IMPT",4))s=&v->sec[3];else if(!memcmp(tag,"GLOB",4))s=&v->sec[4];else if(!memcmp(tag,"FUNC",4))s=&v->sec[5];else if(!memcmp(tag,"CODE",4))s=&v->sec[6];else if(!memcmp(tag,"LINE",4))s=&v->sec[7];else return 1;
    unsigned bit=1u<<(unsigned)(s-v->sec);if(v->sec_seen&bit)return 0;v->sec_seen|=bit;s->p=v->bytes+off;s->n=len;return 1;
}
static int read_count(Cur *c,unsigned *n){return cu32(c,n)&&*n<=1000000;}
static int load_strings(VM *v){Cur c={v->sec[0].p,v->sec[0].n,0};if(!read_count(&c,&v->nstrings)||v->nstrings>1000000)return 0;v->strings=calloc(v->nstrings?v->nstrings:1,sizeof *v->strings);if(!v->strings)return 0;for(unsigned i=0;i<v->nstrings;i++){unsigned n;const unsigned char *p;if(!cu32(&c,&n)||!take(&c,n,&p))return 0;v->strings[i].p=malloc((size_t)n+1);if(!v->strings[i].p)return 0;memcpy(v->strings[i].p,p,n);v->strings[i].p[n]=0;v->strings[i].n=n;}return c.at==c.n;}
static int load_constants(VM *v){Cur c={v->sec[1].p,v->sec[1].n,0};if(!read_count(&c,&v->nconstants)||v->nconstants>1000000)return 0;v->constants=calloc(v->nconstants?v->nconstants:1,sizeof *v->constants);v->const_values=calloc(v->nconstants?v->nconstants:1,sizeof *v->const_values);v->const_ready=calloc(v->nconstants?v->nconstants:1,1);if(!v->constants||!v->const_values||!v->const_ready)return 0;for(unsigned i=0;i<v->nconstants;i++){unsigned k,fl,n;const unsigned char *p;if(!cu8(&c,&k)||!cu8(&c,&fl)||!cu16(&c,&n)||n>8||!take(&c,n,&p))return 0;Constant *x=&v->constants[i];x->kind=k;x->flags=fl;x->len=(unsigned short)n;if(n)memcpy(x->data,p,n);if(fl)return 0;while(c.at&3){if(c.at>=c.n||c.p[c.at]!=0)return 0;c.at++;}if((k==1&&n!=4)||(k==2&&n!=8)||(k==3&&n!=4)||(k==4&&n!=8)||(k==5&&(n!=1||p[0]>1))||(k==6&&(n!=4||rd32(p)>=v->nstrings))||(k==7&&n!=0)||k<1||k>7)return 0;}return c.at==c.n;}
static int load_types(VM *v){Cur c={v->sec[2].p,v->sec[2].n,0};if(!read_count(&c,&v->ntypes)||v->ntypes>100000)return 0;v->types=calloc(v->ntypes?v->ntypes:1,sizeof *v->types);if(!v->types)return 0;for(unsigned i=0;i<v->ntypes;i++){unsigned size;const unsigned char *p;if(!cu32(&c,&size)||!take(&c,size,&p)||size<12)return 0;Cur r={p,size,0};TypeInfo *t=&v->types[i];unsigned fc;if(!cu8(&r,&t->kind)||!cu8(&r,&t->flags)||!cu16(&r,&fc)||!cu32(&r,&t->name)||!cu32(&r,&t->elem)||fc>(size-12)/8||r.at+(size_t)fc*8!=r.n)return 0;if((t->kind!=FBC_T_PTR&&t->kind!=FBC_T_ARRAY&&t->kind!=FBC_T_STRUCT&&t->kind!=FBC_T_ENUM)||(t->flags&~1u)||t->name>=v->nstrings||!valid_type(v,t->elem)||(t->kind!=FBC_T_STRUCT&&fc))return 0;t->fields=fc;t->field_names=fc?calloc(fc,sizeof(unsigned)):NULL;t->field_types=fc?calloc(fc,sizeof(unsigned)):NULL;if(fc&&(!t->field_names||!t->field_types))return 0;for(unsigned j=0;j<fc;j++)if(!cu32(&r,&t->field_names[j])||!cu32(&r,&t->field_types[j])||t->field_names[j]>=v->nstrings||!valid_type(v,t->field_types[j]))return 0;}return c.at==c.n;}
static int load_imports(VM *v){Cur c={v->sec[3].p,v->sec[3].n,0};if(!read_count(&c,&v->nimports)||v->nimports>100000)return 0;v->imports=calloc(v->nimports?v->nimports:1,sizeof *v->imports);if(!v->imports)return 0;for(unsigned i=0;i<v->nimports;i++){unsigned size;const unsigned char *p;if(!cu32(&c,&size)||!take(&c,size,&p)||size<12)return 0;Cur r={p,size,0};Import *x=&v->imports[i];unsigned kind;if(!cu32(&r,&x->name)||!cu32(&r,&x->result)||!cu8(&r,&kind)||!cu8(&r,&x->argc)||!cu16(&r,&x->flags)||x->argc>(size-12)/4||r.at+(size_t)x->argc*4!=r.n||x->name>=v->nstrings||!valid_type(v,x->result)||kind!=1||x->flags)return 0;x->args=x->argc?calloc(x->argc,sizeof(unsigned)):NULL;if(x->argc&&!x->args)return 0;for(unsigned j=0;j<x->argc;j++)if(!cu32(&r,&x->args[j])||!valid_type(v,x->args[j]))return 0;}return c.at==c.n;}
static int load_globals(VM *v){Cur c={v->sec[4].p,v->sec[4].n,0};if(!read_count(&c,&v->nglobals)||v->nglobals>100000)return 0;v->globals=calloc(v->nglobals?v->nglobals:1,sizeof *v->globals);v->global_values=calloc(v->nglobals?v->nglobals:1,sizeof *v->global_values);if(!v->globals||!v->global_values)return 0;for(unsigned i=0;i<v->nglobals;i++){unsigned size;const unsigned char *p;if(!cu32(&c,&size)||!take(&c,size,&p)||size!=16)return 0;Global *g=&v->globals[i];g->name=rd32(p);g->type=rd32(p+4);g->init=rd32(p+8);g->flags=rd32(p+12);if(g->name>=v->nstrings||!valid_type(v,g->type)||(g->flags&~1u)||(g->init!=FBC_NO_INDEX&&g->init>=v->nconstants))return 0;}return c.at==c.n;}
static int load_functions(VM *v){Cur c={v->sec[5].p,v->sec[5].n,0};if(!read_count(&c,&v->nfuncs)||v->nfuncs>100000)return 0;v->funcs=calloc(v->nfuncs?v->nfuncs:1,sizeof *v->funcs);if(!v->funcs)return 0;for(unsigned i=0;i<v->nfuncs;i++){unsigned size;const unsigned char *p;if(!cu32(&c,&size)||!take(&c,size,&p)||size<24)return 0;Cur r={p,size,0};Function *f=&v->funcs[i];if(!cu32(&r,&f->name)||!cu32(&r,&f->off)||!cu32(&r,&f->len)||!cu32(&r,&f->result)||!cu16(&r,&f->argc)||!cu16(&r,&f->nlocals)||!cu16(&r,&f->max_stack)||!cu16(&r,&f->flags)||f->name>=v->nstrings||!valid_type(v,f->result)||f->flags||(size_t)f->argc+f->nlocals>(r.n-r.at)/4||r.at+((size_t)f->argc+f->nlocals)*4!=r.n||f->len>v->sec[6].n||f->off>v->sec[6].n-f->len)return 0;unsigned total=f->argc+f->nlocals;f->slot_types=total?calloc(total,sizeof(unsigned)):NULL;if(total&&!f->slot_types)return 0;for(unsigned j=0;j<total;j++)if(!cu32(&r,&f->slot_types[j])||!valid_type(v,f->slot_types[j]))return 0;}return c.at==c.n;}
static int load_lines(VM *v){Cur c={v->sec[7].p,v->sec[7].n,0};if(!read_count(&c,&v->nlines)||v->nlines>1000000||c.n-c.at!=(size_t)v->nlines*16)return 0;v->lines=calloc(v->nlines?v->nlines:1,sizeof *v->lines);if(!v->lines)return 0;for(unsigned i=0;i<v->nlines;i++){if(!cu32(&c,&v->lines[i].off)||!cu32(&c,&v->lines[i].file)||!cu32(&c,&v->lines[i].line)||!cu32(&c,&v->lines[i].col)||v->lines[i].file>=v->nstrings||v->lines[i].off>=v->sec[6].n)return 0;if(i&&v->lines[i].off<v->lines[i-1].off)return 0;}return 1;}
static int load_file(VM *v,const char *path){FILE *f=fopen(path,"rb");if(!f){
#ifdef MERLINOS
        fprintf(stderr,"flvm: cannot open '%s'\n",path);
#else
        fprintf(stderr,"flvm: cannot open '%s': %s\n",path,strerror(errno));
#endif
        return 0;}if(fseek(f,0,SEEK_END)||ftell(f)<0){fclose(f);return 0;}long z=ftell(f);if(z<16||z>268435456L){fprintf(stderr,"flvm: invalid FBC file size\n");fclose(f);return 0;}rewind(f);v->bytes=malloc((size_t)z);if(!v->bytes){fclose(f);return 0;}v->size=(size_t)z;if(fread(v->bytes,1,v->size,f)!=v->size){fclose(f);return 0;}fclose(f);if(memcmp(v->bytes,FBC_MAGIC,4)||rd16(v->bytes+4)!=FBC_MAJOR||rd16(v->bytes+6)>FBC_MINOR||rd32(v->bytes+8)!=v->size||rd16(v->bytes+14)!=0){fprintf(stderr,"flvm: invalid or unsupported FBC header\n");return 0;}unsigned ns=rd16(v->bytes+12);size_t dsz=16+(size_t)ns*12;if(ns>FBC_MAX_SECTIONS||dsz>v->size){fprintf(stderr,"flvm: invalid section directory\n");return 0;}for(unsigned i=0;i<ns;i++){const unsigned char *e=v->bytes+16+i*12;unsigned off=rd32(e+4),len=rd32(e+8);if((off&3)||off<dsz||off>v->size||len>v->size-off){fprintf(stderr,"flvm: section outside file or misaligned\n");return 0;}for(unsigned j=0;j<i;j++){const unsigned char *q=v->bytes+16+j*12;unsigned qo=rd32(q+4),ql=rd32(q+8);if(off<qo+ql&&qo<off+len){fprintf(stderr,"flvm: overlapping sections\n");return 0;}}if(!parse_section(v,e,off,len)){fprintf(stderr,"flvm: duplicate section\n");return 0;}}
    if(v->sec_seen!=0xff){fprintf(stderr,"flvm: required section missing\n");return 0;}if(!load_strings(v)){fprintf(stderr,"flvm: malformed STRS section\n");return 0;}if(!load_constants(v)){fprintf(stderr,"flvm: malformed CONS section\n");return 0;}if(!load_types(v)){fprintf(stderr,"flvm: malformed TYPE section\n");return 0;}if(!load_imports(v)){fprintf(stderr,"flvm: malformed IMPT section\n");return 0;}if(!load_globals(v)){fprintf(stderr,"flvm: malformed GLOB section\n");return 0;}if(!load_functions(v)){fprintf(stderr,"flvm: malformed FUNC section\n");return 0;}if(!load_lines(v)){fprintf(stderr,"flvm: malformed LINE section\n");return 0;}return 1;}

static unsigned insn_len(unsigned op){if(op==FBC_PUSH_CONST||op==FBC_LOAD_GLOBAL||op==FBC_STORE_GLOBAL||op==FBC_NEW_STRUCT)return 5;if(op==FBC_LOAD_LOCAL||op==FBC_STORE_LOCAL)return 3;if(op==FBC_JMP||op==FBC_JMP_IF_FALSE||op==FBC_JMP_IF_TRUE)return 5;if(op==FBC_CALL||op==FBC_CALL_IMPORT)return 6;if(op==FBC_NEW_ARRAY||op==FBC_FIELD_GET||op==FBC_FIELD_SET)return 7;if(op==FBC_NOP||op==FBC_PUSH_NULL||op==FBC_DUP||op==FBC_POP||op==FBC_RET||op==FBC_RET_VOID||op==FBC_STR_CONCAT||op==FBC_STR_EQ||op==FBC_STR_LEN||op==FBC_ARRAY_GET||op==FBC_ARRAY_SET||op==FBC_ARRAY_LEN||(op>=FBC_I32_ADD&&op<=FBC_I32_GE)||(op>=FBC_I64_ADD&&op<=FBC_I64_GE)||(op>=FBC_F32_ADD&&op<=FBC_F32_GE)||(op>=FBC_F64_ADD&&op<=FBC_F64_GE)||(op>=FBC_I32_AND&&op<=FBC_I32_SHR)||(op>=FBC_I64_AND&&op<=FBC_I64_SHR)||(op>=FBC_I64_TO_F32&&op<=FBC_BOOLIFY)||(op>=FBC_I32_TO_I64&&op<=FBC_F64_TO_I32))return 1;return 0;}
static int is_cond_branch(unsigned op){return op==FBC_JMP_IF_FALSE||op==FBC_JMP_IF_TRUE;}
static int is_binary(unsigned op){return (op>=FBC_I32_ADD&&op<=FBC_I32_MOD)||(op>=FBC_I32_EQ&&op<=FBC_I32_GE)||(op>=FBC_I64_ADD&&op<=FBC_I64_MOD)||(op>=FBC_I64_EQ&&op<=FBC_I64_GE)||(op>=FBC_F32_ADD&&op<=FBC_F32_DIV)||(op>=FBC_F32_EQ&&op<=FBC_F32_GE)||(op>=FBC_F64_ADD&&op<=FBC_F64_DIV)||(op>=FBC_F64_EQ&&op<=FBC_F64_GE)||(op>=FBC_I32_AND&&op<=FBC_I32_SHR)||(op>=FBC_I64_AND&&op<=FBC_I64_SHR)||op==FBC_STR_CONCAT||op==FBC_STR_EQ;}
static int verify_function(VM *v,unsigned fi){Function *f=&v->funcs[fi];size_t start=f->off,end=start+f->len;unsigned char *boundary=calloc((size_t)f->len+1,1);if(!boundary)return 0;size_t pc=start;while(pc<end){boundary[pc-start]=1;unsigned op=v->sec[6].p[pc];unsigned len=insn_len(op);if(!len||len>end-pc){free(boundary);return 0;}if(op==FBC_PUSH_CONST&&rd32(v->sec[6].p+pc+1)>=v->nconstants){free(boundary);return 0;}if((op==FBC_LOAD_LOCAL||op==FBC_STORE_LOCAL)&&rd16(v->sec[6].p+pc+1)>=f->argc+f->nlocals){free(boundary);return 0;}if((op==FBC_LOAD_GLOBAL||op==FBC_STORE_GLOBAL)&&rd32(v->sec[6].p+pc+1)>=v->nglobals){free(boundary);return 0;}if(op==FBC_CALL){unsigned id=rd32(v->sec[6].p+pc+1),argc=v->sec[6].p[pc+5];if(id>=v->nfuncs||argc!=v->funcs[id].argc){free(boundary);return 0;}}if(op==FBC_CALL_IMPORT){unsigned id=rd32(v->sec[6].p+pc+1),argc=v->sec[6].p[pc+5];if(id>=v->nimports||argc!=v->imports[id].argc){free(boundary);return 0;}}if(op==FBC_NEW_ARRAY&&(!valid_type(v,rd32(v->sec[6].p+pc+1))||type_kind(v,rd32(v->sec[6].p+pc+1))!=FBC_T_ARRAY)){free(boundary);return 0;}if(op==FBC_NEW_STRUCT&&type_kind(v,rd32(v->sec[6].p+pc+1))!=FBC_T_STRUCT){free(boundary);return 0;}if((op==FBC_FIELD_GET||op==FBC_FIELD_SET)){unsigned t=rd32(v->sec[6].p+pc+1),field=rd16(v->sec[6].p+pc+5);TypeInfo *ti=type_info(v,t);if(!ti||ti->kind!=FBC_T_STRUCT||field>=ti->fields){free(boundary);return 0;}}pc+=len;}if(pc!=end){free(boundary);return 0;}boundary[f->len]=1;for(pc=start;pc<end;pc+=insn_len(v->sec[6].p[pc])){unsigned op=v->sec[6].p[pc];if(op==FBC_JMP||is_cond_branch(op)){int32_t rel=(int32_t)rd32(v->sec[6].p+pc+1);int64_t dst=(int64_t)pc+5+rel;if(dst<(int64_t)start||dst>=(int64_t)end||!boundary[(size_t)dst-start]){free(boundary);return 0;}}}
    /* Abstract stack-depth pass: catches underflow and inconsistent branch
       merges before any program code can execute. */
    int *depth=malloc(((size_t)f->len+1)*sizeof(int));size_t *queue=malloc(((size_t)f->len+1)*sizeof(size_t));if(!depth||!queue){free(boundary);free(depth);free(queue);return 0;}for(size_t i=0;i<=f->len;i++)depth[i]=-1;size_t qh=0,qt=0;depth[0]=0;queue[qt++]=start;int okay=1;
    while(qh<qt&&okay){pc=queue[qh++];int d=depth[pc-start];unsigned op=v->sec[6].p[pc],len=insn_len(op),pop=0,push=0;if(op==FBC_PUSH_CONST||op==FBC_PUSH_NULL||op==FBC_LOAD_LOCAL||op==FBC_LOAD_GLOBAL)push=1;else if(op==FBC_STORE_LOCAL||op==FBC_STORE_GLOBAL||op==FBC_POP||is_cond_branch(op)||op==FBC_STR_LEN||op==FBC_ARRAY_LEN||op==FBC_FIELD_GET||op==FBC_RET)pop=1;else if(op==FBC_DUP){pop=1;push=2;}else if(is_binary(op))pop=2,push=1;else if(op==FBC_ARRAY_GET)pop=2,push=1;else if(op==FBC_ARRAY_SET)pop=3;else if(op==FBC_FIELD_SET)pop=2;else if(op==FBC_NEW_ARRAY){pop=rd16(v->sec[6].p+pc+5);push=1;}else if(op==FBC_NEW_STRUCT)push=1;else if(op==FBC_CALL){unsigned id=rd32(v->sec[6].p+pc+1);pop=v->funcs[id].argc;push=type_kind(v,v->funcs[id].result)!=FBC_T_VOID;}else if(op==FBC_CALL_IMPORT){unsigned id=rd32(v->sec[6].p+pc+1);pop=v->imports[id].argc;push=type_kind(v,v->imports[id].result)!=FBC_T_VOID;}else if(op==FBC_RET_VOID||op==FBC_TRAP){}else if(op==FBC_JMP||op==FBC_NOP){}else if(op==FBC_I32_NEG||op==FBC_I64_NEG||op==FBC_F32_NEG||op==FBC_F64_NEG||op==FBC_BIT_NOT||op==FBC_BOOL_NOT||op==FBC_BOOLIFY||op==FBC_I32_TO_I64||op==FBC_I64_TO_I32||op==FBC_F32_TO_F64||op==FBC_F64_TO_F32||op==FBC_I32_TO_F32||op==FBC_I32_TO_F64||op==FBC_F32_TO_I32||op==FBC_F64_TO_I32||op==FBC_I64_TO_F32||op==FBC_I64_TO_F64||op==FBC_F32_TO_I64||op==FBC_F64_TO_I64)pop=1,push=1;else if(op==FBC_STR_CONCAT||op==FBC_STR_EQ)pop=2,push=1;else if(op==FBC_NEW_ARRAY||op==FBC_ARRAY_GET||op==FBC_ARRAY_SET||op==FBC_ARRAY_LEN||op==FBC_NEW_STRUCT||op==FBC_FIELD_GET||op==FBC_FIELD_SET){}else {okay=0;break;}
        if(op==FBC_FIELD_GET)push=1;
        if(op==FBC_BOOLIFY)pop=1,push=1;
        if(d<(int)pop||d-(int)pop+(int)push>65535){okay=0;break;}int nd=d-(int)pop+(int)push;if(nd>(int)f->max_stack){okay=0;break;}if(op==FBC_RET&&(type_kind(v,f->result)==FBC_T_VOID||nd!=0)){okay=0;break;}if(op==FBC_RET_VOID&&type_kind(v,f->result)!=FBC_T_VOID){okay=0;break;}
        size_t succ[2];unsigned sn=0;if(op==FBC_JMP){succ[sn++]=(size_t)((int64_t)pc+5+(int32_t)rd32(v->sec[6].p+pc+1));}else if(is_cond_branch(op)){succ[sn++]=(size_t)((int64_t)pc+5+(int32_t)rd32(v->sec[6].p+pc+1));if(pc+len<end)succ[sn++]=pc+len;}else if(op!=FBC_RET&&op!=FBC_RET_VOID&&op!=FBC_TRAP){if(pc+len<end)succ[sn++]=pc+len;else {okay=0;break;}}
        for(unsigned si=0;si<sn;si++){size_t ix=succ[si]-start;if(depth[ix]<0){depth[ix]=nd;queue[qt++]=succ[si];}else if(depth[ix]!=nd){okay=0;break;}}
    }
    free(boundary);free(depth);free(queue);return okay;
}
static int verify_vm(VM *v){for(unsigned i=0;i<v->nfuncs;i++){Function *f=&v->funcs[i];if(f->off>v->sec[6].n||f->len>v->sec[6].n-f->off)return 0;for(unsigned j=0;j<i;j++){Function *q=&v->funcs[j];if(f->off<q->off+q->len&&q->off<f->off+f->len)return 0;}if(!verify_function(v,i))return 0;}for(unsigned i=0;i<v->nglobals;i++){Global *g=&v->globals[i];if(!valid_type(v,g->type)||(g->init!=FBC_NO_INDEX&&g->init>=v->nconstants))return 0;}return 1;}

static const char *opcode_name(unsigned op){
    switch(op){
    case FBC_NOP:return "NOP";case FBC_PUSH_CONST:return "PUSH_CONST";case FBC_PUSH_NULL:return "PUSH_NULL";
    case FBC_LOAD_LOCAL:return "LOAD_LOCAL";case FBC_STORE_LOCAL:return "STORE_LOCAL";case FBC_LOAD_GLOBAL:return "LOAD_GLOBAL";case FBC_STORE_GLOBAL:return "STORE_GLOBAL";case FBC_DUP:return "DUP";case FBC_POP:return "POP";
    case FBC_I32_ADD:return "I32_ADD";case FBC_I32_SUB:return "I32_SUB";case FBC_I32_MUL:return "I32_MUL";case FBC_I32_DIV:return "I32_DIV";case FBC_I32_MOD:return "I32_MOD";case FBC_I32_NEG:return "I32_NEG";case FBC_I32_EQ:return "I32_EQ";case FBC_I32_NE:return "I32_NE";case FBC_I32_LT:return "I32_LT";case FBC_I32_LE:return "I32_LE";case FBC_I32_GT:return "I32_GT";case FBC_I32_GE:return "I32_GE";
    case FBC_I64_ADD:return "I64_ADD";case FBC_I64_SUB:return "I64_SUB";case FBC_I64_MUL:return "I64_MUL";case FBC_I64_DIV:return "I64_DIV";case FBC_I64_MOD:return "I64_MOD";case FBC_I64_NEG:return "I64_NEG";case FBC_I64_EQ:return "I64_EQ";case FBC_I64_NE:return "I64_NE";case FBC_I64_LT:return "I64_LT";case FBC_I64_LE:return "I64_LE";case FBC_I64_GT:return "I64_GT";case FBC_I64_GE:return "I64_GE";
    case FBC_F32_ADD:return "F32_ADD";case FBC_F32_SUB:return "F32_SUB";case FBC_F32_MUL:return "F32_MUL";case FBC_F32_DIV:return "F32_DIV";case FBC_F32_NEG:return "F32_NEG";case FBC_F32_EQ:return "F32_EQ";case FBC_F32_NE:return "F32_NE";case FBC_F32_LT:return "F32_LT";case FBC_F32_LE:return "F32_LE";case FBC_F32_GT:return "F32_GT";case FBC_F32_GE:return "F32_GE";
    case FBC_F64_ADD:return "F64_ADD";case FBC_F64_SUB:return "F64_SUB";case FBC_F64_MUL:return "F64_MUL";case FBC_F64_DIV:return "F64_DIV";case FBC_F64_NEG:return "F64_NEG";case FBC_F64_EQ:return "F64_EQ";case FBC_F64_NE:return "F64_NE";case FBC_F64_LT:return "F64_LT";case FBC_F64_LE:return "F64_LE";case FBC_F64_GT:return "F64_GT";case FBC_F64_GE:return "F64_GE";
    case FBC_JMP:return "JMP";case FBC_JMP_IF_FALSE:return "JMP_IF_FALSE";case FBC_JMP_IF_TRUE:return "JMP_IF_TRUE";case FBC_CALL:return "CALL";case FBC_CALL_IMPORT:return "CALL_IMPORT";case FBC_RET:return "RET";case FBC_RET_VOID:return "RET_VOID";
    case FBC_I32_TO_I64:return "I32_TO_I64";case FBC_I64_TO_I32:return "I64_TO_I32";case FBC_F32_TO_F64:return "F32_TO_F64";case FBC_F64_TO_F32:return "F64_TO_F32";case FBC_I32_TO_F32:return "I32_TO_F32";case FBC_I32_TO_F64:return "I32_TO_F64";case FBC_F32_TO_I32:return "F32_TO_I32";case FBC_F64_TO_I32:return "F64_TO_I32";
    case FBC_STR_CONCAT:return "STR_CONCAT";case FBC_STR_EQ:return "STR_EQ";case FBC_STR_LEN:return "STR_LEN";case FBC_NEW_ARRAY:return "NEW_ARRAY";case FBC_ARRAY_GET:return "ARRAY_GET";case FBC_ARRAY_SET:return "ARRAY_SET";case FBC_ARRAY_LEN:return "ARRAY_LEN";case FBC_NEW_STRUCT:return "NEW_STRUCT";case FBC_FIELD_GET:return "FIELD_GET";case FBC_FIELD_SET:return "FIELD_SET";
    case FBC_I32_AND:return "I32_AND";case FBC_I32_OR:return "I32_OR";case FBC_I32_XOR:return "I32_XOR";case FBC_I32_SHL:return "I32_SHL";case FBC_I32_SHR:return "I32_SHR";case FBC_I64_AND:return "I64_AND";case FBC_I64_OR:return "I64_OR";case FBC_I64_XOR:return "I64_XOR";case FBC_I64_SHL:return "I64_SHL";case FBC_I64_SHR:return "I64_SHR";
    case FBC_I64_TO_F32:return "I64_TO_F32";case FBC_I64_TO_F64:return "I64_TO_F64";case FBC_F32_TO_I64:return "F32_TO_I64";case FBC_F64_TO_I64:return "F64_TO_I64";case FBC_BIT_NOT:return "BIT_NOT";case FBC_TRAP:return "TRAP";case FBC_BOOL_NOT:return "BOOL_NOT";case FBC_BOOLIFY:return "BOOLIFY";default:return "<invalid>";
    }
}
static void dump_quoted(const unsigned char *p,size_t n){putchar('"');for(size_t i=0;i<n;i++){unsigned char c=p[i];if(c=='\\'||c=='"'){putchar('\\');putchar(c);}else if(c=='\n')fputs("\\n",stdout);else if(c=='\r')fputs("\\r",stdout);else if(c=='\t')fputs("\\t",stdout);else if(c<0x20||c==0x7f)printf("\\x%02x",c);else putchar(c);}putchar('"');}
static void disassemble(VM *v){
    for(unsigned i=0;i<v->nconstants;i++){Constant *c=&v->constants[i];printf("#C%u = ",i);switch(c->kind){case 1:printf("I32 %" PRId32,(int32_t)rd32(c->data));break;case 2:printf("I64 %" PRId64,(int64_t)rd64(c->data));break;case 3:{uint32_t u=rd32(c->data);float x;memcpy(&x,&u,4);printf("F32 %.9g",(double)x);break;}case 4:{uint64_t u=rd64(c->data);double x;memcpy(&x,&u,8);printf("F64 %.17g",x);break;}case 5:printf("BOOL %u",c->data[0]?1:0);break;case 6:{unsigned sid=rd32(c->data);printf("STR ");if(sid<v->nstrings)dump_quoted((unsigned char*)v->strings[sid].p,v->strings[sid].n);else fputs("<bad-string>",stdout);break;}case 7:fputs("NULL",stdout);break;default:printf("KIND_%u",c->kind);break;}putchar('\n');}
    for(unsigned i=0;i<v->nimports;i++)printf("@I%u = HOST %s/%u -> type#%u\n",i,vstr(v,v->imports[i].name),v->imports[i].argc,v->imports[i].result);
    const unsigned char *code=v->sec[6].p;
    for(unsigned fi=0;fi<v->nfuncs;fi++){Function *f=&v->funcs[fi];printf("@F%u = FUNC %s argc=%u locals=%u maxstack=%u\n",fi,vstr(v,f->name),f->argc,f->nlocals,f->max_stack);size_t pc=f->off,end=pc+f->len;while(pc<end){size_t at=pc;unsigned op=code[pc++];printf("  &L%04zx: %-15s",at-f->off,opcode_name(op));if(op==FBC_PUSH_CONST)printf(" #C%u",rd32(code+pc));else if(op==FBC_LOAD_LOCAL||op==FBC_STORE_LOCAL)printf(" $L%u",rd16(code+pc));else if(op==FBC_LOAD_GLOBAL||op==FBC_STORE_GLOBAL)printf(" $G%u",rd32(code+pc));else if(op==FBC_CALL)printf(" @F%u, argc=%u",rd32(code+pc),code[pc+4]);else if(op==FBC_CALL_IMPORT)printf(" @I%u, argc=%u",rd32(code+pc),code[pc+4]);else if(op==FBC_JMP||is_cond_branch(op)){int32_t rel=(int32_t)rd32(code+pc);printf(" &L%04" PRIx64,(uint64_t)((int64_t)(at-f->off)+5+rel));}else if(op==FBC_NEW_ARRAY||op==FBC_FIELD_GET||op==FBC_FIELD_SET)printf(" type#%u, field/count=%u",rd32(code+pc),rd16(code+pc+4));else if(op==FBC_NEW_STRUCT)printf(" type#%u",rd32(code+pc));putchar('\n');pc=at+insn_len(op);}}
}

static Value const_value(VM *v,unsigned i){if(i>=v->nconstants)return val(0,FBC_T_NULL);if(v->const_ready[i])return v->const_values[i];Constant *c=&v->constants[i];Value x=val(0,FBC_T_NULL);switch(c->kind){case 1:x=val((uint32_t)rd32(c->data),FBC_T_I32);break;case 2:x=val(rd64(c->data),FBC_T_I64);break;case 3:x=val(rd32(c->data),FBC_T_F32);break;case 4:x=val(rd64(c->data),FBC_T_F64);break;case 5:x=val(c->data[0],FBC_T_BOOL);break;case 6:{unsigned sid=rd32(c->data);if(sid>=v->nstrings){vm_error(v,0,0,"string constant references an invalid string id");break;}x=val(new_string(v,v->strings[sid].p,v->strings[sid].n),FBC_T_STR);break;}case 7:x=val(0,FBC_T_NULL);break;default:vm_error(v,0,0,"invalid constant kind");break;}v->const_values[i]=x;v->const_ready[i]=1;return x;}
static int str_eq(VM *v,Value a,Value b){if(!a.bits||!b.bits)return a.bits==b.bits;VString x,y;if(!string_value(v,a,&x)||!string_value(v,b,&y))return 0;return x.n==y.n&&!memcmp(x.p,y.p,x.n);}
static unsigned char *guest_range(VM *v,uint64_t address,size_t n){
    if(!v->guest_memory||address<VM_GUEST_BASE)return NULL;
    uint64_t off=address-VM_GUEST_BASE;
    if(off>v->guest_memory_used||n>v->guest_memory_used-(size_t)off)return NULL;
    return v->guest_memory+(size_t)off;
}
static uint64_t guest_alloc(VM *v,size_t n){
    if(!n)n=1;
    if(n>SIZE_MAX-7)return 0;
    n=(n+7)&~(size_t)7;
    if(v->guest_memory_used>VM_GUEST_MEMORY_SIZE||n>VM_GUEST_MEMORY_SIZE-v->guest_memory_used)return 0;
    size_t need=v->guest_memory_used+n;
    if(need>v->guest_memory_size){
        size_t capacity=v->guest_memory_size?v->guest_memory_size:4096;
        while(capacity<need){
            if(capacity>VM_GUEST_MEMORY_SIZE/2){capacity=VM_GUEST_MEMORY_SIZE;break;}
            capacity*=2;
        }
        unsigned char *grown=realloc(v->guest_memory,capacity);
        if(!grown)return 0;
        memset(grown+v->guest_memory_size,0,capacity-v->guest_memory_size);
        v->guest_memory=grown;
        v->guest_memory_size=capacity;
    }
    size_t off=v->guest_memory_used;v->guest_memory_used=need;
    return (uint64_t)VM_GUEST_BASE+off;
}
static int32_t guest_i32(Value x){return (int32_t)(uint32_t)x.bits;}
static Value host_string(VM *v,const void *p,size_t n,unsigned result,unsigned fi,unsigned pc){uint64_t ref=new_string(v,p,n);if(!ref){vm_error(v,fi,pc,"out of memory creating VM string");return val(0,result);}return val(ref,result);}
static void fmt_append(char out[512],size_t *used,const void *src,size_t n){if(*used>=511)return;if(n>511-*used)n=511-*used;if(n)memcpy(out+*used,src,n);*used+=n;}
static Value import_call(VM *v,unsigned id,Value *a,unsigned argc,unsigned fi,unsigned pc){Import *im=&v->imports[id];const char *name=vstr(v,im->name);Value ret=zero_value(v,im->result);if(argc!=im->argc){vm_error(v,fi,pc,"host import argument count mismatch");return ret;}
    if(!strcmp(name,"std.print")||!strcmp(name,"__print")||!strcmp(name,"print")||!strcmp(name,"print_var")){if(argc!=1){vm_error(v,fi,pc,"print expects exactly one argument");return ret;}print_value(v,a[0]);putchar('\n');return ret;}
    if(!strcmp(name,"str_concat")){if(argc!=2){vm_error(v,fi,pc,"str_concat expects two strings");return ret;}VString x,y;if(!string_value(v,a[0],&x)||!string_value(v,a[1],&y)||x.n>SIZE_MAX-y.n){vm_error(v,fi,pc,"invalid string passed to str_concat");return ret;}size_t n=x.n+y.n;char *p=malloc(n?n:1);if(!p){vm_error(v,fi,pc,"out of memory concatenating string");return ret;}memcpy(p,x.p,x.n);memcpy(p+x.n,y.p,y.n);ret=val(new_string(v,p,n),FBC_T_STR);free(p);return ret;}
    if(!strcmp(name,"str_format")){
        if(argc<1){vm_error(v,fi,pc,"str_format needs a format string");return ret;}
        VString fmt;if(!string_value(v,a[0],&fmt)){vm_error(v,fi,pc,"str_format first argument is not a string");return ret;}
        char out[512];size_t used=0;unsigned ai=1;
        for(size_t i=0;i<fmt.n&&used<511;i++){
            unsigned char c=(unsigned char)fmt.p[i];if(!c)break;
            if(c!='%'){fmt_append(out,&used,&c,1);continue;}
            if(i+1>=fmt.n){fmt_append(out,&used,"%",1);continue;}
            unsigned char spec=(unsigned char)fmt.p[i+1];if(spec=='%'){fmt_append(out,&used,"%",1);i++;continue;}
            if(spec=='d'||spec=='s'){
                i++;if(ai>=argc)continue;
                if(spec=='d'){char num[48];int n=snprintf(num,sizeof num,"%" PRId32,guest_i32(a[ai++]));if(n>0)fmt_append(out,&used,num,(size_t)n);}
                else {VString s;if(!string_value(v,a[ai++],&s)){vm_error(v,fi,pc,"str_format string argument is not a string");return ret;}fmt_append(out,&used,s.p,s.n);}
                continue;
            }
            fmt_append(out,&used,"%",1);
        }
        return host_string(v,out,used,im->result,fi,pc);
    }
    if(!strcmp(name,"_flr_str_len")||!strcmp(name,"_flr_strlen")){VString s;if(argc!=1||!string_value(v,a[0],&s)){vm_error(v,fi,pc,"invalid string length call");return ret;}return val(s.n,FBC_T_I32);}
    if(!strcmp(name,"_flr_str_eq")){if(argc!=2){vm_error(v,fi,pc,"string equality expects two arguments");return ret;}return val(str_eq(v,a[0],a[1]),FBC_T_I32);}
    if(!strcmp(name,"_flr_str_to_int")){VString s;if(argc!=1||!string_value(v,a[0],&s)){vm_error(v,fi,pc,"invalid string-to-integer call");return ret;}size_t i=0;int neg=0;if(i<s.n&&s.p[i]=='-'){neg=1;i++;}uint32_t x=0;while(i<s.n&&s.p[i]>='0'&&s.p[i]<='9'){x=x*10u+(uint32_t)(s.p[i]-'0');i++;}if(neg)x=0u-x;return val(x,FBC_T_I32);}
    if(!strcmp(name,"_flr_int_to_str")){if(argc!=1){vm_error(v,fi,pc,"integer-to-string expects one argument");return ret;}char b[64];int n=snprintf(b,sizeof b,"%" PRId32,(int32_t)a[0].bits);return val(new_string(v,b,(size_t)n),FBC_T_STR);}
    if(!strcmp(name,"_flr_abs")){int32_t x=(int32_t)a[0].bits;return val((uint32_t)(x<0?-(uint32_t)x:(uint32_t)x),FBC_T_I32);}
    if(!strcmp(name,"_flr_min")||!strcmp(name,"_flr_max")){if(argc!=2){vm_error(v,fi,pc,"min/max expects two arguments");return ret;}int32_t x=(int32_t)a[0].bits,y=(int32_t)a[1].bits;return val((uint32_t)(!strcmp(name,"_flr_min")?(x<y?x:y):(x>y?x:y)),FBC_T_I32);}
    if(!strcmp(name,"to_int")||!strcmp(name,"to_long")||!strcmp(name,"to_float")||!strcmp(name,"to_double")){if(argc!=1){vm_error(v,fi,pc,"numeric conversion expects one argument");return ret;}double d=0;unsigned k=type_kind(v,a[0].type);if(k==FBC_T_F32){uint32_t u=(uint32_t)a[0].bits;float f;memcpy(&f,&u,4);d=f;}else if(k==FBC_T_F64)memcpy(&d,&a[0].bits,8);else if(k==FBC_T_I64)d=(double)(int64_t)a[0].bits;else d=(double)(int32_t)a[0].bits;if(!strcmp(name,"to_int")){if(!isfinite(d)||d<INT32_MIN||d>INT32_MAX){vm_error(v,fi,pc,"to_int value out of range");return ret;}return val((uint32_t)(int32_t)d,FBC_T_I32);}if(!strcmp(name,"to_long")){if(!isfinite(d)||d<(double)INT64_MIN||d>=(double)INT64_MAX){vm_error(v,fi,pc,"to_long value out of range");return ret;}return val((uint64_t)(int64_t)d,FBC_T_I64);}if(!strcmp(name,"to_float")){float f=(float)d;uint32_t u;memcpy(&u,&f,4);return val(u,FBC_T_F32);}memcpy(&ret.bits,&d,8);ret.type=FBC_T_F64;return ret;}
    if(!strcmp(name,"_flr_read_line")||!strcmp(name,"_flr_input_str")){if(!strcmp(name,"_flr_input_str")&&argc==1)print_value(v,a[0]);char *line=NULL;size_t cap=0;long n;
#ifdef MERLINOS
        n=fbc_getline(&line,&cap);
#else
        n=(long)getline(&line,&cap,stdin);
#endif
        if (n < 0) { n = 0; }
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
            line[--n] = 0;
        }
        ret = val(new_string(v, line, (size_t)n), FBC_T_STR);
        free(line);
        return ret;
    }
    if(!strcmp(name,"_flr_stdin_eof"))return val(feof(stdin)?1:0,FBC_T_I32);
    if(!strcmp(name,"_flr_assert")){
        if(argc!=2){vm_error(v,fi,pc,"_flr_assert expects condition and message");return ret;}
        if(!value_truth(v,a[0])){fputs("assertion failed: ",stderr);print_value(v,a[1]);fputc('\n',stderr);exit(1);}return ret;
    }
    if(!strcmp(name,"_flr_free"))return ret;
    if(!strcmp(name,"_flr_alloc")){
        if(argc!=1){vm_error(v,fi,pc,"_flr_alloc expects one size argument");return ret;}
        int32_t n=guest_i32(a[0]);if(n<0){vm_error(v,fi,pc,"_flr_alloc received a negative size");return ret;}
        uint64_t p=guest_alloc(v,(size_t)n);if(!p){vm_error(v,fi,pc,"Falcon VM guest heap exhausted (64 MiB)");return ret;}
        return val((uint32_t)p,im->result);
    }
    if(!strcmp(name,"__peek")||!strcmp(name,"__peekb")||!strcmp(name,"__peekd")||!strcmp(name,"__peekl")){
        if(argc!=1){vm_error(v,fi,pc,"memory read intrinsic expects one address");return ret;}
        size_t width=!strcmp(name,"__peekb")?1:(!strcmp(name,"__peek")?4:8);unsigned char *p=guest_range(v,(uint32_t)a[0].bits,width);if(!p){vm_error(v,fi,pc,"memory read outside the VM guest heap");return ret;}
        uint64_t bits=0;for(size_t i=0;i<width;i++)bits|=(uint64_t)p[i]<<(8*i);return val(bits,im->result);
    }
    if(!strcmp(name,"__poke")||!strcmp(name,"__pokeb")||!strcmp(name,"__poked")||!strcmp(name,"__pokel")){
        if(argc!=2){vm_error(v,fi,pc,"memory write intrinsic expects address and value");return ret;}
        size_t width=!strcmp(name,"__pokeb")?1:(!strcmp(name,"__poke")?4:8);unsigned char *p=guest_range(v,(uint32_t)a[0].bits,width);if(!p){vm_error(v,fi,pc,"memory write outside the VM guest heap");return ret;}
        for(size_t i=0;i<width;i++)p[i]=(unsigned char)(a[1].bits>>(8*i));
        return ret;
    }
    if(!strcmp(name,"__memset")||!strcmp(name,"__memcpy")){
        if(argc!=3){vm_error(v,fi,pc,"memory intrinsic expects address, value/source, and length");return ret;}
        int32_t count=guest_i32(a[2]);if(count<0){vm_error(v,fi,pc,"memory intrinsic received a negative length");return ret;}
        unsigned char *dst=guest_range(v,(uint32_t)a[0].bits,(size_t)count);if(!dst){vm_error(v,fi,pc,"memory operation outside the VM guest heap");return ret;}
        if(!strcmp(name,"__memset"))memset(dst,(unsigned char)a[1].bits,(size_t)count);
        else{unsigned char *src=guest_range(v,(uint32_t)a[1].bits,(size_t)count);if(!src){vm_error(v,fi,pc,"memory copy source outside the VM guest heap");return ret;}memmove(dst,src,(size_t)count);}
        return val((uint32_t)a[0].bits,im->result);
    }
    if(!strcmp(name,"__rdtsc")){
#ifdef MERLINOS
        return val(fbc_read_tsc(),im->result);
#else
        struct timespec ts;if(clock_gettime(CLOCK_MONOTONIC,&ts)){vm_error(v,fi,pc,"monotonic clock is unavailable");return ret;}
        uint64_t ns=(uint64_t)ts.tv_sec*UINT64_C(1000000000)+(uint64_t)ts.tv_nsec;return val(ns,im->result);
#endif
    }
    if(!strcmp(name,"__syscall")){
        if(argc<1){vm_error(v,fi,pc,"__syscall requires a syscall number");return ret;}
        int32_t nr=guest_i32(a[0]);
#ifdef MERLINOS
        /* Preserve the small FBC i386 runtime ABI without forwarding guest
           syscall numbers to the Merlin kernel. */
        if(nr==1){exit(argc>1?(unsigned char)a[1].bits:0);}
        if(nr==3){if(argc<4){vm_error(v,fi,pc,"read syscall needs fd, buffer, and length");return ret;}int32_t fd=guest_i32(a[1]),count=guest_i32(a[3]);if(fd!=0||count<0||count>16*1024*1024){vm_error(v,fi,pc,"VM read accepts stdin and at most 16 MiB");return ret;}unsigned char *p=guest_range(v,(uint32_t)a[2].bits,(size_t)count);if(!p){vm_error(v,fi,pc,"syscall read buffer is outside the VM guest heap");return ret;}int got=0;while(got<count){int ch=getchar();if(ch==EOF)break;p[got++]=(unsigned char)ch;}return val((uint32_t)got,im->result);}
        if(nr==4){if(argc<4){vm_error(v,fi,pc,"write syscall needs fd, buffer, and length");return ret;}int32_t fd=guest_i32(a[1]),count=guest_i32(a[3]);if((fd!=1&&fd!=2)||count<0||count>16*1024*1024){vm_error(v,fi,pc,"VM write accepts stdout/stderr and at most 16 MiB");return ret;}const unsigned char *p;size_t n=(size_t)count;if(a[2].type==FBC_T_STR){VString s;if(!string_value(v,a[2],&s)){vm_error(v,fi,pc,"invalid string passed to syscall write");return ret;}if(n>s.n)n=s.n;p=(const unsigned char *)s.p;}else{p=guest_range(v,(uint32_t)a[2].bits,n);if(!p){vm_error(v,fi,pc,"syscall write buffer is outside the VM guest heap");return ret;}}size_t wrote=fwrite(p,1,n,fd==2?stderr:stdout);fflush(fd==2?stderr:stdout);return val((uint32_t)wrote,im->result);}
        vm_error(v,fi,pc,"FBC VM permits only exit, stdin read, and bounded stdout/stderr write syscalls");return ret;
#else
        /* Deliberately expose only harmless, bounded Linux i386 calls. A VM
           program must not gain arbitrary host syscall access. */
        if(nr==1){exit(argc>1?(unsigned char)a[1].bits:0);}
        if(nr==3){if(argc<4){vm_error(v,fi,pc,"Linux read syscall needs fd, buffer, and length");return ret;}int32_t fd=guest_i32(a[1]),count=guest_i32(a[3]);if(fd!=0||count<0||count>16*1024*1024){vm_error(v,fi,pc,"VM syscall read accepts stdin and at most 16 MiB");return ret;}unsigned char *p=guest_range(v,(uint32_t)a[2].bits,(size_t)count);if(!p){vm_error(v,fi,pc,"syscall read buffer is outside the VM guest heap");return ret;}ssize_t r=read(fd,p,(size_t)count);return val((uint32_t)(r<0?-errno:r),im->result);}
        if(nr==4){if(argc<4){vm_error(v,fi,pc,"Linux write syscall needs fd, buffer, and length");return ret;}int32_t fd=guest_i32(a[1]),count=guest_i32(a[3]);if((fd!=1&&fd!=2)||count<0||count>16*1024*1024){vm_error(v,fi,pc,"VM syscall write accepts stdout/stderr and at most 16 MiB");return ret;}VString s;if(a[2].type==FBC_T_STR){if(!string_value(v,a[2],&s)){vm_error(v,fi,pc,"invalid string passed to syscall write");return ret;}size_t n=(size_t)count;if(n>s.n)n=s.n;ssize_t w=write(fd,s.p,n);return val((uint32_t)(w<0?-errno:w),im->result);}unsigned char *p=guest_range(v,(uint32_t)a[2].bits,(size_t)count);if(!p){vm_error(v,fi,pc,"syscall write buffer is outside the VM guest heap");return ret;}ssize_t w=write(fd,p,(size_t)count);return val((uint32_t)(w<0?-errno:w),im->result);}
        vm_error(v,fi,pc,"FBC VM permits only Linux i386 exit, stdin read, and bounded stdout/stderr write syscalls");return ret;
#endif
    }
    if(!strcmp(name,"_flr_exit")){exit(argc?(int)a[0].bits:0);}
    snprintf(v->error,sizeof v->error,"unsupported FBC host import '%s'",name);v->error_func=fi;v->error_pc=pc;return ret;
}

static int pop_value(VM *v,Value *st,size_t *sp,Value *x,unsigned fi,unsigned pc){if(!*sp){vm_error(v,fi,pc,"operand stack underflow");return 0;}*x=st[--*sp];return 1;}
static int push_value(VM *v,Value *st,size_t *sp,size_t cap,Value x,unsigned fi,unsigned pc){if(*sp>=cap){vm_error(v,fi,pc,"operand stack overflow");return 0;}st[(*sp)++]=x;return 1;}
static Value run_func(VM *v,unsigned fi,Value *args,unsigned argc,int *hasret);
static Value run_func(VM *v,unsigned fi,Value *args,unsigned argc,int *hasret){
    Value none=val(0,FBC_T_VOID);*hasret=0;if(fi>=v->nfuncs){vm_error(v,fi,0,"invalid function id");return none;}if(v->depth++>=1024){v->depth--;vm_error(v,fi,0,"maximum Falcon call depth (1024) exceeded");return none;}
    Function *f=&v->funcs[fi];if(argc!=f->argc){vm_error(v,fi,0,"function argument count mismatch");v->depth--;return none;}unsigned total=f->argc+f->nlocals;Value *locals=calloc(total?total:1,sizeof *locals);size_t cap=f->max_stack?f->max_stack:4096;if(cap<64)cap=64;if(cap>65536)cap=65536;Value *st=malloc(cap*sizeof *st);if(!locals||!st){free(locals);free(st);vm_error(v,fi,0,"out of memory creating call frame");v->depth--;return none;}for(unsigned i=0;i<total;i++)locals[i]=zero_value(v,f->slot_types[i]);for(unsigned i=0;i<argc;i++)locals[i]=args[i];size_t sp=0;size_t begin=f->off,end=begin+f->len,pc=begin;Value result=none;
    while(pc<end&&!v->error[0]){unsigned cur=(unsigned)pc,op=v->sec[6].p[pc++];Value a,b,x;uint32_t u32;uint16_t u16;int32_t rel;switch(op){
    case FBC_NOP:break;
    case FBC_PUSH_CONST:u32=rd32(v->sec[6].p+pc);pc+=4;if(!push_value(v,st,&sp,cap,const_value(v,u32),fi,cur))break;break;
    case FBC_PUSH_NULL:push_value(v,st,&sp,cap,val(0,FBC_T_NULL),fi,cur);break;
    case FBC_LOAD_LOCAL:u16=rd16(v->sec[6].p+pc);pc+=2;if(u16>=total){vm_error(v,fi,cur,"invalid local slot");break;}push_value(v,st,&sp,cap,locals[u16],fi,cur);break;
    /* A VOID slot is reserved for ABF lowering temporaries: unlike a declared
       FBC local, it keeps the runtime type carried by the register value. */
    case FBC_STORE_LOCAL:u16=rd16(v->sec[6].p+pc);pc+=2;if(u16>=total||!pop_value(v,st,&sp,&x,fi,cur))break;if(f->slot_types[u16]!=FBC_T_VOID)x.type=f->slot_types[u16];locals[u16]=x;break;
    case FBC_LOAD_GLOBAL:u32=rd32(v->sec[6].p+pc);pc+=4;if(u32>=v->nglobals){vm_error(v,fi,cur,"invalid global slot");break;}push_value(v,st,&sp,cap,v->global_values[u32],fi,cur);break;
    case FBC_STORE_GLOBAL:u32=rd32(v->sec[6].p+pc);pc+=4;if(u32>=v->nglobals||!pop_value(v,st,&sp,&x,fi,cur))break;x.type=v->globals[u32].type;v->global_values[u32]=x;break;
    case FBC_DUP:if(!sp){vm_error(v,fi,cur,"operand stack underflow at DUP");break;}push_value(v,st,&sp,cap,st[sp-1],fi,cur);break;
    case FBC_POP:pop_value(v,st,&sp,&x,fi,cur);break;
    case FBC_JMP:rel=(int32_t)rd32(v->sec[6].p+pc);pc=(size_t)((int64_t)pc+4+rel);break;
    case FBC_JMP_IF_FALSE:case FBC_JMP_IF_TRUE:rel=(int32_t)rd32(v->sec[6].p+pc);pc+=4;if(!pop_value(v,st,&sp,&x,fi,cur))break;if(value_truth(v,x)==(op==FBC_JMP_IF_TRUE))pc=(size_t)((int64_t)pc+rel);break;
    case FBC_CALL:case FBC_CALL_IMPORT:{u32=rd32(v->sec[6].p+pc);unsigned ac=v->sec[6].p[pc+4];pc+=5;if(ac>sp){vm_error(v,fi,cur,"call argument stack underflow");break;}Value *av=ac?malloc(ac*sizeof *av):NULL;if(ac&&!av){vm_error(v,fi,cur,"out of memory marshalling call");break;}for(unsigned j=ac;j>0;j--)av[j-1]=st[--sp];int hr=0;if(op==FBC_CALL){Value rv=run_func(v,u32,av,ac,&hr);if(hr)push_value(v,st,&sp,cap,rv,fi,cur);}else{Value rv=import_call(v,u32,av,ac,fi,cur);if(type_kind(v,v->imports[u32].result)!=FBC_T_VOID&&!v->error[0])push_value(v,st,&sp,cap,rv,fi,cur);}free(av);break;}
    case FBC_RET:if(pop_value(v,st,&sp,&result,fi,cur)){*hasret=1;pc=end;}break;
    case FBC_RET_VOID:*hasret=1;pc=end;break;
    case FBC_I32_ADD:case FBC_I32_SUB:case FBC_I32_MUL:case FBC_I32_DIV:case FBC_I32_MOD:case FBC_I32_EQ:case FBC_I32_NE:case FBC_I32_LT:case FBC_I32_LE:case FBC_I32_GT:case FBC_I32_GE:case FBC_I32_AND:case FBC_I32_OR:case FBC_I32_XOR:case FBC_I32_SHL:case FBC_I32_SHR:
        if(!pop_value(v,st,&sp,&b,fi,cur)||!pop_value(v,st,&sp,&a,fi,cur)){break;}
        {uint32_t l=(uint32_t)a.bits,r=(uint32_t)b.bits,z=0;int32_t sl=(int32_t)l,sr=(int32_t)r;unsigned tk=FBC_T_I32;switch(op){case FBC_I32_ADD:z=l+r;break;case FBC_I32_SUB:z=l-r;break;case FBC_I32_MUL:z=l*r;break;case FBC_I32_DIV:if(!sr){vm_error(v,fi,cur,"integer division by zero");break;}if(sl==INT32_MIN&&sr==-1)z=(uint32_t)INT32_MIN;else z=(uint32_t)(sl/sr);break;case FBC_I32_MOD:if(!sr){vm_error(v,fi,cur,"integer modulo by zero");break;}z=(sl==INT32_MIN&&sr==-1)?0:(uint32_t)(sl%sr);break;case FBC_I32_EQ:z=sl==sr;tk=FBC_T_BOOL;break;case FBC_I32_NE:z=sl!=sr;tk=FBC_T_BOOL;break;case FBC_I32_LT:z=sl<sr;tk=FBC_T_BOOL;break;case FBC_I32_LE:z=sl<=sr;tk=FBC_T_BOOL;break;case FBC_I32_GT:z=sl>sr;tk=FBC_T_BOOL;break;case FBC_I32_GE:z=sl>=sr;tk=FBC_T_BOOL;break;case FBC_I32_AND:z=l&r;break;case FBC_I32_OR:z=l|r;break;case FBC_I32_XOR:z=l^r;break;case FBC_I32_SHL:if(r>=32){vm_error(v,fi,cur,"shift count out of range");break;}z=l<<r;break;case FBC_I32_SHR:if(r>=32){vm_error(v,fi,cur,"shift count out of range");break;}z=(uint32_t)(sl>>r);break;}if(!v->error[0])push_value(v,st,&sp,cap,val(z,tk),fi,cur);}break;
    case FBC_I64_ADD:case FBC_I64_SUB:case FBC_I64_MUL:case FBC_I64_DIV:case FBC_I64_MOD:case FBC_I64_EQ:case FBC_I64_NE:case FBC_I64_LT:case FBC_I64_LE:case FBC_I64_GT:case FBC_I64_GE:case FBC_I64_AND:case FBC_I64_OR:case FBC_I64_XOR:case FBC_I64_SHL:case FBC_I64_SHR:
        if(!pop_value(v,st,&sp,&b,fi,cur)||!pop_value(v,st,&sp,&a,fi,cur)){break;}
        {uint64_t l=a.bits,r=b.bits,z=0;int64_t sl=(int64_t)l,sr=(int64_t)r;unsigned tk=FBC_T_I64;switch(op){case FBC_I64_ADD:z=l+r;break;case FBC_I64_SUB:z=l-r;break;case FBC_I64_MUL:z=l*r;break;case FBC_I64_DIV:if(!sr){vm_error(v,fi,cur,"integer division by zero");break;}if(sl==INT64_MIN&&sr==-1)z=(uint64_t)INT64_MIN;else z=(uint64_t)(sl/sr);break;case FBC_I64_MOD:if(!sr){vm_error(v,fi,cur,"integer modulo by zero");break;}z=(sl==INT64_MIN&&sr==-1)?0:(uint64_t)(sl%sr);break;case FBC_I64_EQ:z=sl==sr;tk=FBC_T_BOOL;break;case FBC_I64_NE:z=sl!=sr;tk=FBC_T_BOOL;break;case FBC_I64_LT:z=sl<sr;tk=FBC_T_BOOL;break;case FBC_I64_LE:z=sl<=sr;tk=FBC_T_BOOL;break;case FBC_I64_GT:z=sl>sr;tk=FBC_T_BOOL;break;case FBC_I64_GE:z=sl>=sr;tk=FBC_T_BOOL;break;case FBC_I64_AND:z=l&r;break;case FBC_I64_OR:z=l|r;break;case FBC_I64_XOR:z=l^r;break;case FBC_I64_SHL:if(r>=64){vm_error(v,fi,cur,"shift count out of range");break;}z=l<<r;break;case FBC_I64_SHR:if(r>=64){vm_error(v,fi,cur,"shift count out of range");break;}z=(uint64_t)(sl>>r);break;}if(!v->error[0])push_value(v,st,&sp,cap,val(z,tk),fi,cur);}break;
    case FBC_F32_ADD:case FBC_F32_SUB:case FBC_F32_MUL:case FBC_F32_DIV:case FBC_F32_EQ:case FBC_F32_NE:case FBC_F32_LT:case FBC_F32_LE:case FBC_F32_GT:case FBC_F32_GE:
    case FBC_F64_ADD:case FBC_F64_SUB:case FBC_F64_MUL:case FBC_F64_DIV:case FBC_F64_EQ:case FBC_F64_NE:case FBC_F64_LT:case FBC_F64_LE:case FBC_F64_GT:case FBC_F64_GE:{if(!pop_value(v,st,&sp,&b,fi,cur)||!pop_value(v,st,&sp,&a,fi,cur))break;int f32=op>=FBC_F32_ADD&&op<=FBC_F32_GE;double l,r,z;unsigned base=f32?FBC_F32_ADD:FBC_F64_ADD;if(f32){uint32_t u=(uint32_t)a.bits,w=(uint32_t)b.bits;float x,y;memcpy(&x,&u,4);memcpy(&y,&w,4);l=x;r=y;}else{memcpy(&l,&a.bits,8);memcpy(&r,&b.bits,8);}unsigned ix=op-base;unsigned tk=f32?FBC_T_F32:FBC_T_F64;if(ix==0)z=l+r;else if(ix==1)z=l-r;else if(ix==2)z=l*r;else if(ix==3)z=l/r;else{tk=FBC_T_BOOL;if(ix==5)z=l==r;else if(ix==6)z=l!=r;else if(ix==7)z=l<r;else if(ix==8)z=l<=r;else if(ix==9)z=l>r;else z=l>=r;}if(tk==FBC_T_F32){float q=(float)z;uint32_t u;memcpy(&u,&q,4);push_value(v,st,&sp,cap,val(u,tk),fi,cur);}else if(tk==FBC_T_F64){uint64_t u;memcpy(&u,&z,8);push_value(v,st,&sp,cap,val(u,tk),fi,cur);}else push_value(v,st,&sp,cap,val((uint64_t)z,tk),fi,cur);break;}
    case FBC_I32_NEG:case FBC_I64_NEG:case FBC_F32_NEG:case FBC_F64_NEG:case FBC_BIT_NOT:case FBC_BOOL_NOT:case FBC_BOOLIFY:
        if(!pop_value(v,st,&sp,&x,fi,cur)){break;}
        if(op==FBC_I32_NEG)x=val((uint32_t)(0-(uint32_t)x.bits),FBC_T_I32);else if(op==FBC_I64_NEG)x=val(0-x.bits,FBC_T_I64);else if(op==FBC_F32_NEG)x=val((uint32_t)x.bits^0x80000000u,FBC_T_F32);else if(op==FBC_F64_NEG)x=val(x.bits^UINT64_C(0x8000000000000000),FBC_T_F64);else if(op==FBC_BIT_NOT)x=val(~x.bits,x.type);else if(op==FBC_BOOLIFY)x=val(value_truth(v,x),FBC_T_BOOL);else x=val(!value_truth(v,x),FBC_T_BOOL);push_value(v,st,&sp,cap,x,fi,cur);break;
    case FBC_I32_TO_I64:if(!pop_value(v,st,&sp,&x,fi,cur))break;push_value(v,st,&sp,cap,val((uint64_t)(int64_t)(int32_t)x.bits,FBC_T_I64),fi,cur);break;
    case FBC_I64_TO_I32:if(!pop_value(v,st,&sp,&x,fi,cur))break;push_value(v,st,&sp,cap,val((uint32_t)x.bits,FBC_T_I32),fi,cur);break;
    case FBC_I32_TO_F32:case FBC_I32_TO_F64:case FBC_I64_TO_F32:case FBC_I64_TO_F64:case FBC_F32_TO_F64:case FBC_F64_TO_F32:case FBC_F32_TO_I32:case FBC_F64_TO_I32:case FBC_F32_TO_I64:case FBC_F64_TO_I64:
        if(!pop_value(v,st,&sp,&x,fi,cur)){break;}
        {unsigned sk=type_kind(v,x.type);double d;if(sk==FBC_T_F32){uint32_t q=(uint32_t)x.bits;float z;memcpy(&z,&q,4);d=z;}else if(sk==FBC_T_F64)memcpy(&d,&x.bits,8);else if(sk==FBC_T_I64)d=(double)(int64_t)x.bits;else d=(double)(int32_t)x.bits;Value cv;if(op==FBC_I32_TO_F32||op==FBC_I64_TO_F32||op==FBC_F64_TO_F32){float q=(float)d;uint32_t bits;memcpy(&bits,&q,4);cv=val(bits,FBC_T_F32);}else if(op==FBC_I32_TO_F64||op==FBC_I64_TO_F64||op==FBC_F32_TO_F64){uint64_t bits;memcpy(&bits,&d,8);cv=val(bits,FBC_T_F64);}else if(op==FBC_F32_TO_I32||op==FBC_F64_TO_I32){if(!isfinite(d)||d<INT32_MIN||d>INT32_MAX){vm_error(v,fi,cur,"float-to-int conversion out of range");break;}cv=val((uint32_t)(int32_t)d,FBC_T_I32);}else{if(!isfinite(d)||d<(double)INT64_MIN||d>=(double)INT64_MAX){vm_error(v,fi,cur,"float-to-long conversion out of range");break;}cv=val((uint64_t)(int64_t)d,FBC_T_I64);}push_value(v,st,&sp,cap,cv,fi,cur);}break;
    case FBC_STR_CONCAT:case FBC_STR_EQ:if(!pop_value(v,st,&sp,&b,fi,cur)||!pop_value(v,st,&sp,&a,fi,cur))break;if(op==FBC_STR_EQ)push_value(v,st,&sp,cap,val(str_eq(v,a,b),FBC_T_BOOL),fi,cur);else{VString x,y;if(!string_value(v,a,&x)||!string_value(v,b,&y)||x.n>SIZE_MAX-y.n){vm_error(v,fi,cur,"invalid string concat operands");break;}size_t n=x.n+y.n;char *p=malloc(n?n:1);if(!p){vm_error(v,fi,cur,"out of memory concatenating string");break;}memcpy(p,x.p,x.n);memcpy(p+x.n,y.p,y.n);uint64_t ref=new_string(v,p,n);free(p);if(!v->error[0])push_value(v,st,&sp,cap,val(ref,FBC_T_STR),fi,cur);}break;
    case FBC_STR_LEN:if(!pop_value(v,st,&sp,&x,fi,cur))break;{VString s;if(!string_value(v,x,&s)||s.n>INT32_MAX){vm_error(v,fi,cur,"invalid or oversized string length");break;}push_value(v,st,&sp,cap,val(s.n,FBC_T_I32),fi,cur);}break;
    case FBC_NEW_ARRAY:{u32=rd32(v->sec[6].p+pc);u16=rd16(v->sec[6].p+pc+4);pc+=6;if(u16>sp){vm_error(v,fi,cur,"array initializer stack underflow");break;}Object *o=calloc(1,sizeof *o);if(!o){vm_error(v,fi,cur,"out of memory allocating array");break;}o->kind=OBJ_ARRAY;o->type=u32;o->n=u16;o->u.items=u16?calloc(u16,sizeof(Value)):NULL;if(u16&&!o->u.items){free(o);vm_error(v,fi,cur,"out of memory allocating array elements");break;}for(unsigned j=u16;j>0;j--)o->u.items[j-1]=st[--sp];uint64_t ref=new_object(v,o);push_value(v,st,&sp,cap,val(ref,u32),fi,cur);break;}
    case FBC_ARRAY_GET:if(!pop_value(v,st,&sp,&b,fi,cur)||!pop_value(v,st,&sp,&a,fi,cur))break;{Object *o=object(v,a.bits,OBJ_ARRAY);int64_t ix=(int64_t)b.bits;if(!o||ix<0||(uint64_t)ix>=o->n){vm_error(v,fi,cur,"array index out of bounds or invalid array");break;}push_value(v,st,&sp,cap,o->u.items[ix],fi,cur);}break;
    case FBC_ARRAY_SET:if(!pop_value(v,st,&sp,&x,fi,cur)||!pop_value(v,st,&sp,&b,fi,cur)||!pop_value(v,st,&sp,&a,fi,cur))break;{Object *o=object(v,a.bits,OBJ_ARRAY);int64_t ix=(int64_t)b.bits;if(!o||ix<0||(uint64_t)ix>=o->n){vm_error(v,fi,cur,"array index out of bounds or invalid array");break;}o->u.items[ix]=x;}break;
    case FBC_ARRAY_LEN:if(!pop_value(v,st,&sp,&x,fi,cur))break;{Object *o=object(v,x.bits,OBJ_ARRAY);if(!o||o->n>INT32_MAX){vm_error(v,fi,cur,"invalid array reference");break;}push_value(v,st,&sp,cap,val(o->n,FBC_T_I32),fi,cur);}break;
    case FBC_NEW_STRUCT:u32=rd32(v->sec[6].p+pc);pc+=4;{TypeInfo *t=type_info(v,u32);if(!t||t->kind!=FBC_T_STRUCT){vm_error(v,fi,cur,"NEW_STRUCT requires a struct type");break;}Object *o=calloc(1,sizeof *o);if(!o){vm_error(v,fi,cur,"out of memory allocating struct");break;}o->kind=OBJ_STRUCT;o->type=u32;o->n=t->fields;o->u.items=o->n?calloc(o->n,sizeof(Value)):NULL;if(o->n&&!o->u.items){free(o);vm_error(v,fi,cur,"out of memory allocating struct fields");break;}for(size_t j=0;j<o->n;j++)o->u.items[j]=zero_value(v,t->field_types[j]);push_value(v,st,&sp,cap,val(new_object(v,o),u32),fi,cur);}break;
    case FBC_FIELD_GET:case FBC_FIELD_SET:{u32=rd32(v->sec[6].p+pc);u16=rd16(v->sec[6].p+pc+4);pc+=6;if(op==FBC_FIELD_SET&&!pop_value(v,st,&sp,&b,fi,cur))break;if(!pop_value(v,st,&sp,&a,fi,cur))break;Object *o=object(v,a.bits,OBJ_STRUCT);if(!o||o->type!=u32||u16>=o->n){vm_error(v,fi,cur,"invalid struct field access");break;}if(op==FBC_FIELD_SET)o->u.items[u16]=b;else push_value(v,st,&sp,cap,o->u.items[u16],fi,cur);}break;
    case FBC_TRAP:vm_error(v,fi,cur,"Falcon assertion failed");break;
    default:vm_error(v,fi,cur,"invalid opcode reached during execution");break;
    }}
    free(locals);free(st);v->depth--;return result;
}

static int find_func(VM *v,const char *name){for(unsigned i=0;i<v->nfuncs;i++)if(!strcmp(vstr(v,v->funcs[i].name),name))return (int)i;return -1;}
static void show_error(VM *v){if(!v->error[0])return;const char *file="<bytecode>";unsigned line=0;unsigned off=v->error_pc;Function *f=v->error_func<v->nfuncs?&v->funcs[v->error_func]:NULL;if(f)off+=f->off;for(unsigned i=0;i<v->nlines;i++){if(v->lines[i].off>off)break;file=vstr(v,v->lines[i].file);line=v->lines[i].line;}fprintf(stderr,"flvm: %s",v->error);if(line)fprintf(stderr," at %s:%u",file,line);if(f)fprintf(stderr," in %s",vstr(v,f->name));fputc('\n',stderr);}
static void cleanup(VM *v){if(v->strings)for(unsigned i=0;i<v->nstrings;i++)free(v->strings[i].p);if(v->types)for(unsigned i=0;i<v->ntypes;i++){free(v->types[i].field_names);free(v->types[i].field_types);}if(v->imports)for(unsigned i=0;i<v->nimports;i++)free(v->imports[i].args);if(v->funcs)for(unsigned i=0;i<v->nfuncs;i++)free(v->funcs[i].slot_types);for(size_t i=0;i<v->nobjects;i++)object_destroy(v->objects[i]);free(v->objects);free(v->guest_memory);free(v->strings);free(v->constants);free(v->types);free(v->imports);free(v->globals);free(v->funcs);free(v->lines);free(v->global_values);free(v->const_values);free(v->const_ready);free(v->bytes);}
int main(int argc, char **argv)
{
    int check_only = 0, disassemble_only = 0;
    const char *path = NULL;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--check")) { check_only = 1; }
        else if (!strcmp(argv[i], "--disassemble") || !strcmp(argv[i], "-d")) {
            disassemble_only = 1;
        } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            puts("Falcon VM (FBC v1)\nusage: flvm [--check|--disassemble] program.fbc\n       flvm program.fbc");
            return 0;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "flvm: unknown option '%s'\n", argv[i]);
            return 2;
        } else if (path) {
            fputs("flvm: expected one .fbc file\n", stderr);
            return 2;
        } else {
            path = argv[i];
        }
    }
    if (!path) {
#ifdef MERLINOS
        /* MZygote keeps the interpreter resident and ready as a background
           service. Executions are dispatched by the shell with a file path. */
        puts("flvm: FBC runtime service ready");
        for (;;) { merlin_sleep_ms(1000); }
#else
        fputs("usage: flvm [--check|--disassemble] program.fbc\n", stderr);
        return 2;
#endif
    }
    VM v = {0};
    if (!load_file(&v, path)) { cleanup(&v); return 1; }
    if (!verify_vm(&v)) {
        fputs("flvm: bytecode verification failed\n", stderr);
        cleanup(&v);
        return 1;
    }
    if (disassemble_only) { disassemble(&v); cleanup(&v); return 0; }
    if (check_only) {
        printf("FBC v%u.%u valid: %u functions, %u constants, %u imports\n",
            FBC_MAJOR, FBC_MINOR, v.nfuncs, v.nconstants, v.nimports);
        cleanup(&v);
        return 0;
    }
    for(unsigned i=0;i<v.nglobals;i++){Global *g=&v.globals[i];v.global_values[i]=g->init==FBC_NO_INDEX?zero_value(&v,g->type):const_value(&v,g->init);v.global_values[i].type=g->type;}
    int mainid=find_func(&v,"main");if(mainid<0){fputs("flvm: no main() function in FBC file\n",stderr);cleanup(&v);return 1;}int hasret=0;Value r=run_func(&v,(unsigned)mainid,NULL,0,&hasret);if(v.error[0]){show_error(&v);cleanup(&v);return 1;}int status=0;if(hasret&&type_kind(&v,r.type)==FBC_T_I32)status=(unsigned char)r.bits;cleanup(&v);return status;}
