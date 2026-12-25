/* FBC v1 emitter. Included in falconc.c after the native backend so it can
 * consume the same checked AST and registries. */
#include "fbc.h"

typedef struct { unsigned char *p; size_t n,cap; } FBuf;
typedef struct { char *s; } FStr;
typedef struct { unsigned char kind,flags; unsigned char data[8]; unsigned short len; } FConst;
typedef struct { TypeRef *t; unsigned id; } FType;
typedef struct { char *name; unsigned result; unsigned argc; unsigned *args; } FImport;
typedef struct { Node *node; unsigned name; size_t code_off,code_len; unsigned *slots; unsigned nslots,cslots; unsigned max_stack; } FFunc;
typedef struct { unsigned off,file,line,col; } FLine;
typedef struct { char *name; unsigned slot; int is_global; unsigned gid; } FBind;
typedef struct { size_t at; } FPatch;
typedef struct { size_t *breaks,*continues; unsigned nb,nc,cb,cc; int is_loop; size_t continue_target; } FLoop;

static FBuf fb_code,fb_strings,fb_consts,fb_types,fb_imports,fb_globals,fb_funcs,fb_lines;
static FStr fb_strs[16384]; static unsigned fb_nstr;
static FConst fb_cons[16384]; static unsigned fb_ncon;
static FType fb_ty[2048]; static unsigned fb_nty;
static FImport fb_imp[2048]; static unsigned fb_nimp;
static FFunc fb_fn[2048]; static unsigned fb_nfn;
static FLine fb_line[65536]; static unsigned fb_nline;
static FBind fb_bind[65535]; static unsigned fb_nbind,fb_nextslot;
static Node *fb_prog,*fb_cur_node; static FFunc *fb_cur_fn;
static size_t fb_code_base;
static FLoop fb_loops[256]; static unsigned fb_nloop;
static unsigned fb_gid[4096];
static size_t fb_fall[4096]; static unsigned fb_nfall;
static Node *fb_defers[256]; static unsigned fb_ndefer;

static void fb_need(FBuf *b,size_t n){
    if(n>SIZE_MAX-b->n)die("FBC section size overflow");
    size_t want=b->n+n;if(want<=b->cap)return;
    size_t cap=b->cap?b->cap:128;while(cap<want){if(cap>SIZE_MAX/2){cap=want;break;}cap*=2;}
    unsigned char *p=realloc(b->p,cap);if(!p)die("out of memory building FBC file");b->p=p;b->cap=cap;
}
static void fb_u8(FBuf *b,unsigned v){fb_need(b,1);b->p[b->n++]=(unsigned char)v;}
static void fb_u16(FBuf *b,unsigned v){fb_need(b,2);b->p[b->n++]=(unsigned char)v;b->p[b->n++]=(unsigned char)(v>>8);}
static void fb_u32(FBuf *b,uint32_t v){fb_need(b,4);for(int i=0;i<4;i++)b->p[b->n++]=(unsigned char)(v>>(i*8));}
static void fb_bytes(FBuf *b,const void *p,size_t n){fb_need(b,n);if(n)memcpy(b->p+b->n,p,n);b->n+=n;}
static void fb_patch_u32(FBuf *b,size_t at,uint32_t v){if(at+4>b->n)die("internal FBC patch outside section");for(int i=0;i<4;i++)b->p[at+i]=(unsigned char)(v>>(i*8));}
static unsigned fb_string(const char *s){
    if(!s)s="";
    for(unsigned i=0;i<fb_nstr;i++)if(strcmp(fb_strs[i].s,s)==0)return i;
    if(fb_nstr>=16384)die("FBC string table limit exceeded");
    fb_strs[fb_nstr].s=xstrdup(s);return fb_nstr++;
}
static int fb_same_type(TypeRef *a,TypeRef *b){
    if(a==b)return 1;
    if(!a||!b||a->kind!=b->kind||a->optional!=b->optional)return 0;
    if(a->name||b->name)if(!a->name||!b->name||strcmp(a->name,b->name))return 0;
    return fb_same_type(a->elem,b->elem);
}
static unsigned fb_type(TypeRef *t){
    if(!t)return FBC_T_VOID;
    if(t->kind==TY_VOID)return FBC_T_VOID;
    if(t->kind==TY_BOOL)return FBC_T_BOOL;
    if(t->kind==TY_INT)return FBC_T_I32;
    if(t->kind==TY_LONG)return FBC_T_I64;
    if(t->kind==TY_FLOAT)return FBC_T_F32;
    if(t->kind==TY_DOUBLE)return FBC_T_F64;
    if(t->kind==TY_STR)return FBC_T_STR;
    if(t->kind==TY_NULL)return FBC_T_NULL;
    for(unsigned i=0;i<fb_nty;i++)if(fb_same_type(fb_ty[i].t,t))return fb_ty[i].id;
    if(fb_nty>=2048)die("FBC type table limit exceeded");
    unsigned id=0x100u+fb_nty++;fb_ty[fb_nty-1].t=t;fb_ty[fb_nty-1].id=id;
    if(t->elem)fb_type(t->elem);
    if(t->kind==TY_STRUCT&&t->name){StructInfo *si=find_struct(t->name);if(si)for(int i=0;i<si->nfields;i++)fb_type(si->fields[i].type);}
    return id;
}
static unsigned fb_const(unsigned kind,const void *p,unsigned n){
    if(n>8)die("internal FBC constant too large");
    for(unsigned i=0;i<fb_ncon;i++)if(fb_cons[i].kind==kind&&fb_cons[i].len==n&&!memcmp(fb_cons[i].data,p,n))return i;
    if(fb_ncon>=16384)die("FBC constant table limit exceeded");
    FConst *c=&fb_cons[fb_ncon];memset(c,0,sizeof *c);c->kind=(unsigned char)kind;c->len=(unsigned short)n;if(n)memcpy(c->data,p,n);return fb_ncon++;
}
static unsigned fb_c_i32(int32_t x){unsigned char q[4];for(int i=0;i<4;i++)q[i]=(unsigned char)((uint32_t)x>>(8*i));return fb_const(1,q,4);}
static unsigned fb_c_i64(int64_t x){unsigned char q[8];for(int i=0;i<8;i++)q[i]=(unsigned char)((uint64_t)x>>(8*i));return fb_const(2,q,8);}
static unsigned fb_c_f32(float x){uint32_t u;memcpy(&u,&x,4);unsigned char q[4];for(int i=0;i<4;i++)q[i]=(unsigned char)(u>>(8*i));return fb_const(3,q,4);}
static unsigned fb_c_f64(double x){uint64_t u;memcpy(&u,&x,8);unsigned char q[8];for(int i=0;i<8;i++)q[i]=(unsigned char)(u>>(8*i));return fb_const(4,q,8);}
static unsigned fb_c_bool(int x){unsigned char q=(unsigned char)!!x;return fb_const(5,&q,1);}
static unsigned fb_c_str(const char *x){unsigned sid=fb_string(x);unsigned char q[4];for(int i=0;i<4;i++)q[i]=(unsigned char)(sid>>(8*i));return fb_const(6,q,4);}
static void fb_line_add(Node *n){if(!n||fb_nline>=65536)return;FLine *l=&fb_line[fb_nline++];l->off=(unsigned)fb_code.n;l->file=fb_string(n->file?n->file:"<input>");l->line=(unsigned)(n->line>0?n->line:1);l->col=1;}
static void fb_op(Node *n,unsigned op){fb_line_add(n);fb_u8(&fb_code,op);}
static void fb_op_u16(Node *n,unsigned op,unsigned v){fb_op(n,op);fb_u16(&fb_code,v);}
static void fb_op_u32(Node *n,unsigned op,uint32_t v){fb_op(n,op);fb_u32(&fb_code,v);}
static void fb_branch(Node *n,unsigned op,size_t target){fb_op(n,op);size_t at=fb_code.n;fb_u32(&fb_code,0);int64_t rel=(int64_t)target-(int64_t)(at+4);if(rel<INT32_MIN||rel>INT32_MAX)die("FBC branch out of range");fb_patch_u32(&fb_code,at,(uint32_t)(int32_t)rel);}
static size_t fb_jump_placeholder(Node *n,unsigned op){fb_op(n,op);size_t at=fb_code.n;fb_u32(&fb_code,0);return at;}
static void fb_patch_jump(size_t at,size_t target){int64_t rel=(int64_t)target-(int64_t)(at+4);if(rel<INT32_MIN||rel>INT32_MAX)die("FBC branch out of range");fb_patch_u32(&fb_code,at,(uint32_t)(int32_t)rel);}
static void fb_loop_add(size_t **v,unsigned *n,unsigned *cap,size_t at){if(*n>=*cap){unsigned nc=*cap?*cap*2:8;size_t *p=realloc(*v,nc*sizeof(size_t));if(!p)die("out of memory lowering FBC branch list");*v=p;*cap=nc;}(*v)[(*n)++]=at;}
static void fb_loop_patch(size_t *v,unsigned n,size_t target){for(unsigned i=0;i<n;i++)fb_patch_jump(v[i],target);}
static void fb_loop_pop(void){if(!fb_nloop)die("internal FBC loop stack underflow");FLoop *l=&fb_loops[--fb_nloop];free(l->breaks);free(l->continues);memset(l,0,sizeof *l);}
static void fb_scope_leave(unsigned base){fb_nbind=base;}
static FBind *fb_find_binding(const char *name){for(unsigned i=fb_nbind;i>0;i--)if(strcmp(fb_bind[i-1].name,name)==0)return &fb_bind[i-1];return NULL;}
static unsigned fb_find_local(const char *name){FBind *b=fb_find_binding(name);return b&&!b->is_global?b->slot:UINT_MAX;}
static void fb_bind_global(const char *name,TypeRef *t,unsigned gid,Node *at){if(fb_nbind>=65535)die("%s:%d: FBC binding limit exceeded",at->file,at->line);fb_bind[fb_nbind++]=(FBind){xstrdup(name),0,1,gid};(void)t;}
static unsigned fb_bind_local(const char *name,TypeRef *t,Node *at){
    if(fb_nbind>=65535||fb_nextslot>=65535)die("%s:%d: FBC function local limit (65535) exceeded",at->file,at->line);
    unsigned slot=fb_nextslot++;fb_bind[fb_nbind++]=(FBind){xstrdup(name),slot,0,0};
    if(fb_cur_fn->nslots>=fb_cur_fn->cslots){fb_cur_fn->cslots=fb_cur_fn->cslots?fb_cur_fn->cslots*2:8;fb_cur_fn->slots=realloc(fb_cur_fn->slots,fb_cur_fn->cslots*sizeof(unsigned));if(!fb_cur_fn->slots)die("out of memory for FBC locals");}
    fb_cur_fn->slots[fb_cur_fn->nslots++]=fb_type(t);return slot;
}
static int fb_global_index(const char *name){for(int i=0;i<ngvars;i++)if(!gvars[i].is_extern&&strcmp(gvars[i].name,name)==0)return (int)fb_gid[i];return -1;}
static unsigned fb_global_from_native(int i){if(i<0||i>=ngvars||gvars[i].is_extern)die("internal FBC global index is invalid");return fb_gid[i];}
static unsigned fb_field_id(TypeRef *t,const char *name){
    if(!t||t->kind!=TY_STRUCT||!t->name)die("FBC: field access requires a known struct type");
    StructInfo *s=find_struct(t->name);if(!s)die("FBC: unknown struct '%s'",t->name);
    for(int i=0;i<s->nfields;i++)if(!strcmp(s->fields[i].name,name))return (unsigned)i;
    die("FBC: struct '%s' has no field '%s'",t->name,name);return 0;
}
static unsigned fb_func_id(const char *name){for(unsigned i=0;i<fb_nfn;i++)if(!strcmp(fb_fn[i].node->fname,name))return i;return UINT_MAX;}
static unsigned fb_import(const char *name,TypeRef *ret,NList *args){
    unsigned argc=args?(unsigned)args->n:0;if(argc>255)die("FBC host call '%s' has more than 255 arguments",name);
    unsigned result=fb_type(ret);unsigned argtypes[255];for(unsigned i=0;i<argc;i++)argtypes[i]=fb_type(args->d[i]->etype);
    for(unsigned i=0;i<fb_nimp;i++){FImport *x=&fb_imp[i];if(strcmp(x->name,name)||x->result!=result||x->argc!=argc)continue;unsigned j=0;for(;j<argc;j++)if(x->args[j]!=argtypes[j])break;if(j==argc)return i;}
    if(fb_nimp>=2048)die("FBC import table limit exceeded");
    FImport *x=&fb_imp[fb_nimp];x->name=xstrdup(name);x->result=result;x->argc=argc;x->args=argc?malloc(argc*sizeof(unsigned)):NULL;if(argc&&!x->args)die("out of memory for FBC imports");if(argc)memcpy(x->args,argtypes,argc*sizeof(unsigned));return fb_nimp++;
}
static void fb_convert(Node *at,TypeRef *from,TypeRef *to){
    if(!from||!to||from->kind==to->kind)return;
    unsigned op=0;
    if(from->kind==TY_INT&&to->kind==TY_LONG)op=FBC_I32_TO_I64;
    else if(from->kind==TY_LONG&&to->kind==TY_INT)op=FBC_I64_TO_I32;
    else if(from->kind==TY_FLOAT&&to->kind==TY_DOUBLE)op=FBC_F32_TO_F64;
    else if(from->kind==TY_DOUBLE&&to->kind==TY_FLOAT)op=FBC_F64_TO_F32;
    else if(from->kind==TY_INT&&to->kind==TY_FLOAT)op=FBC_I32_TO_F32;
    else if(from->kind==TY_INT&&to->kind==TY_DOUBLE)op=FBC_I32_TO_F64;
    else if(from->kind==TY_LONG&&to->kind==TY_FLOAT)op=FBC_I64_TO_F32;
    else if(from->kind==TY_LONG&&to->kind==TY_DOUBLE)op=FBC_I64_TO_F64;
    else if(from->kind==TY_FLOAT&&to->kind==TY_INT)op=FBC_F32_TO_I32;
    else if(from->kind==TY_DOUBLE&&to->kind==TY_INT)op=FBC_F64_TO_I32;
    else if(from->kind==TY_FLOAT&&to->kind==TY_LONG)op=FBC_F32_TO_I64;
    else if(from->kind==TY_DOUBLE&&to->kind==TY_LONG)op=FBC_F64_TO_I64;
    if(op)fb_op(at,op);
}
static void fb_expr(Node *n);
static void fb_expr_as(Node *n,TypeRef *t){
    if(n&&t&&t->kind==TY_STRUCT&&n->kind==N_CALL&&!strcmp(n->callee,"_flr_alloc")){
        fb_op(n,FBC_NEW_STRUCT);fb_u32(&fb_code,fb_type(t));return;
    }
    fb_expr(n);if(n)fb_convert(n,n->etype,t);
}
static void fb_call(Node *n){
    FuncSig *sig=find_func(n->callee);unsigned fid=fb_func_id(n->callee);
    if(fid!=UINT_MAX){
        if(n->args.n>255)die("%s:%d: FBC calls support at most 255 arguments",n->file,n->line);
        for(int i=0;i<n->args.n;i++){TypeRef *want=(sig&&i<sig->params.n)?sig->params.d[i].type:n->args.d[i]->etype;fb_expr_as(n->args.d[i],want);}
        fb_op(n,FBC_CALL);fb_u32(&fb_code,fid);fb_u8(&fb_code,(unsigned)n->args.n);return;
    }
    const char *nm=n->callee;
    if(is_print_dispatch(nm)){nm="std.print";}
    else if(is_intrinsic(nm)&&strcmp(nm,"__arch")==0){
        unsigned c=fb_c_i32(arch);fb_op_u32(n,FBC_PUSH_CONST,c);return;
    } else if(is_intrinsic(nm)){
        if(!strcmp(nm,"__i2f")||!strcmp(nm,"__i2d")||!strcmp(nm,"__f2i")||!strcmp(nm,"__d2i")||!strcmp(nm,"__f2d")||!strcmp(nm,"__d2f")){
            if(n->args.n!=1)die("%s:%d: %s expects one argument",n->file,n->line,nm);
            fb_expr_as(n->args.d[0],n->etype);return;
        }
        if(strcmp(nm,"__syscall")&&strcmp(nm,"__rdtsc")&&strcmp(nm,"__peek")&&strcmp(nm,"__poke")&&strcmp(nm,"__peekb")&&strcmp(nm,"__pokeb")&&strcmp(nm,"__peekd")&&strcmp(nm,"__poked")&&strcmp(nm,"__peekl")&&strcmp(nm,"__pokel")&&strcmp(nm,"__memset")&&strcmp(nm,"__memcpy"))
            die("%s:%d: FBC VM cannot execute privileged hardware intrinsic '%s'",n->file,n->line,nm);
    }
    NList *al=&n->args;unsigned iid=fb_import(nm,n->etype,al);
    for(int i=0;i<n->args.n;i++)fb_expr(n->args.d[i]);
    fb_op(n,FBC_CALL_IMPORT);fb_u32(&fb_code,iid);fb_u8(&fb_code,(unsigned)n->args.n);
}
static void fb_binop(Node *n){
    const char *op=n->op;TypeKind k=n->etype?n->etype->kind:TY_INT;
    if(n->left&&n->right&&n->left->etype&&n->left->etype->kind==TY_STR&&
       (!strcmp(op,"+")||!strcmp(op,"==")||!strcmp(op,"!=")))k=TY_STR;
    else if(n->left&&n->right){TypeKind a=n->left->etype?n->left->etype->kind:TY_INT,b=n->right->etype?n->right->etype->kind:TY_INT;
        if(a==TY_DOUBLE||b==TY_DOUBLE)k=TY_DOUBLE;else if(a==TY_FLOAT||b==TY_FLOAT)k=TY_FLOAT;else if(a==TY_LONG||b==TY_LONG)k=TY_LONG;else k=TY_INT;}
    if(!strcmp(op,"and")||!strcmp(op,"or")){
        fb_expr(n->left);size_t shortj=fb_jump_placeholder(n,!strcmp(op,"and")?FBC_JMP_IF_FALSE:FBC_JMP_IF_TRUE);
        fb_expr(n->right);fb_op(n,FBC_BOOLIFY);size_t done=fb_jump_placeholder(n,FBC_JMP);size_t short_at=fb_code.n;
        unsigned c=fb_c_bool(!strcmp(op,"or"));fb_op_u32(n,FBC_PUSH_CONST,c);size_t after=fb_code.n;
        fb_patch_jump(shortj,short_at);fb_patch_jump(done,after);return;
    }
    TypeRef promoted={0};promoted.kind=k;fb_expr_as(n->left,&promoted);fb_expr_as(n->right,&promoted);
    if(k==TY_STR){
        if(!strcmp(op,"+")||!strcmp(op,"==")||!strcmp(op,"!=")){fb_op(n,!strcmp(op,"+")?FBC_STR_CONCAT:FBC_STR_EQ);if(!strcmp(op,"!="))fb_op(n,FBC_BOOL_NOT);return;}
        die("%s:%d: unsupported string operator '%s' in FBC",n->file,n->line,op);
    }
    unsigned base=k==TY_LONG?FBC_I64_ADD:(k==TY_FLOAT?FBC_F32_ADD:(k==TY_DOUBLE?FBC_F64_ADD:FBC_I32_ADD));
    if(k==TY_FLOAT||k==TY_DOUBLE){
        int idx=-1;if(!strcmp(op,"+"))idx=0;else if(!strcmp(op,"-"))idx=1;else if(!strcmp(op,"*"))idx=2;else if(!strcmp(op,"/"))idx=3;else if(!strcmp(op,"=="))idx=5;else if(!strcmp(op,"!="))idx=6;else if(!strcmp(op,"<"))idx=7;else if(!strcmp(op,"<="))idx=8;else if(!strcmp(op,">") )idx=9;else if(!strcmp(op,">="))idx=10;
        if(idx<0)die("%s:%d: unsupported floating operator '%s' in FBC",n->file,n->line,op);
        fb_op(n,base+(unsigned)idx);return;
    }
    int idx=-1;if(!strcmp(op,"+"))idx=0;else if(!strcmp(op,"-"))idx=1;else if(!strcmp(op,"*"))idx=2;else if(!strcmp(op,"/"))idx=3;else if(!strcmp(op,"%"))idx=4;else if(!strcmp(op,"=="))idx=6;else if(!strcmp(op,"!="))idx=7;else if(!strcmp(op,"<"))idx=8;else if(!strcmp(op,"<="))idx=9;else if(!strcmp(op,">"))idx=10;else if(!strcmp(op,">="))idx=11;
    if(idx>=0){fb_op(n,base+(unsigned)idx);return;}
    unsigned bitbase=k==TY_LONG?FBC_I64_AND:FBC_I32_AND;
    if(!strcmp(op,"&"))fb_op(n,bitbase);else if(!strcmp(op,"|"))fb_op(n,bitbase+1);else if(!strcmp(op,"^"))fb_op(n,bitbase+2);else if(!strcmp(op,"<<"))fb_op(n,bitbase+3);else if(!strcmp(op,">>"))fb_op(n,bitbase+4);else die("%s:%d: unsupported operator '%s' in FBC",n->file,n->line,op);
}
static void fb_expr(Node *n){
    if(!n){fb_op(fb_cur_node,FBC_PUSH_NULL);return;}Node *old=fb_cur_node;fb_cur_node=n;
    switch(n->kind){
    case N_INTLIT:fb_op_u32(n,FBC_PUSH_CONST,fb_c_i32((int32_t)n->ival));break;
    case N_LONGLIT:fb_op_u32(n,FBC_PUSH_CONST,fb_c_i64(n->ival));break;
    case N_FLOATLIT:fb_op_u32(n,FBC_PUSH_CONST,fb_c_f32((float)n->dval));break;
    case N_DOUBLELIT:fb_op_u32(n,FBC_PUSH_CONST,fb_c_f64(n->dval));break;
    case N_STRLIT:fb_op_u32(n,FBC_PUSH_CONST,fb_c_str(n->sval));break;
    case N_BOOLLIT:fb_op_u32(n,FBC_PUSH_CONST,fb_c_bool(n->bval));break;
    case N_NULLLIT:fb_op(n,FBC_PUSH_NULL);break;
    case N_SIZEOF:{TypeRef *t=n->typeref?n->typeref:(n->left?n->left->etype:NULL);fb_op_u32(n,FBC_PUSH_CONST,fb_c_i32(sizeof_type(t)));break;}
    case N_IDENT:{FBind *b=fb_find_binding(n->name);unsigned slot=fb_find_local(n->name);if(b&&b->is_global)fb_op_u32(n,FBC_LOAD_GLOBAL,b->gid);else if(slot!=UINT_MAX)fb_op_u16(n,FBC_LOAD_LOCAL,slot);else{int g=fb_global_index(n->name);if(g<0)die("%s:%d: FBC cannot resolve variable '%s'",n->file,n->line,n->name);fb_op_u32(n,FBC_LOAD_GLOBAL,(unsigned)g);}break;}
    case N_FIELD:{if(n->etype&&n->etype->kind==TY_ENUM&&n->left->kind==N_IDENT&&find_enum(n->left->name)){fb_op_u32(n,FBC_PUSH_CONST,fb_c_i32((int32_t)n->ival));break;}fb_expr(n->left);fb_op(n,FBC_FIELD_GET);fb_u32(&fb_code,fb_type(n->left->etype));fb_u16(&fb_code,fb_field_id(n->left->etype,n->sval));break;}
    case N_INDEX:fb_expr(n->left);fb_expr(n->right);fb_op(n,FBC_ARRAY_GET);break;
    case N_ARRAYLIT:for(int i=0;i<n->elems.n;i++)fb_expr_as(n->elems.d[i],n->etype?n->etype->elem:NULL);if(n->elems.n>65535)die("%s:%d: array literal exceeds FBC element limit",n->file,n->line);fb_op(n,FBC_NEW_ARRAY);fb_u32(&fb_code,fb_type(n->etype));fb_u16(&fb_code,(unsigned)n->elems.n);break;
    case N_UNOP:fb_expr(n->left);if(!strcmp(n->op,"-")){if(n->etype->kind==TY_LONG)fb_op(n,FBC_I64_NEG);else if(n->etype->kind==TY_FLOAT)fb_op(n,FBC_F32_NEG);else if(n->etype->kind==TY_DOUBLE)fb_op(n,FBC_F64_NEG);else fb_op(n,FBC_I32_NEG);}else if(!strcmp(n->op,"~"))fb_op(n,FBC_BIT_NOT);else if(!strcmp(n->op,"not"))fb_op(n,FBC_BOOL_NOT);else die("%s:%d: unsupported unary operator '%s'",n->file,n->line,n->op);break;
    case N_BINOP:fb_binop(n);break;
    case N_CALL:{
        if(!strcmp(n->callee,"len")&&n->args.n==1){fb_expr(n->args.d[0]);if(n->args.d[0]->etype&&n->args.d[0]->etype->kind==TY_ARRAY)fb_op(n,FBC_ARRAY_LEN);else fb_op(n,FBC_STR_LEN);break;}
        fb_call(n);break;
    }
    default:die("%s:%d: FBC expression codegen does not support AST kind %d",n->file,n->line,n->kind);
    }
    fb_cur_node=old;
}
static void fb_store(Node *lv,TypeRef *src){
    if(lv->kind==N_IDENT){FBind *b=fb_find_binding(lv->name);unsigned slot=fb_find_local(lv->name);if(b&&b->is_global){fb_convert(lv,src,lv->etype);fb_op_u32(lv,FBC_STORE_GLOBAL,b->gid);}else if(slot!=UINT_MAX){fb_convert(lv,src,lv->etype);fb_op_u16(lv,FBC_STORE_LOCAL,slot);}else{int g=fb_global_index(lv->name);if(g<0)die("%s:%d: unresolved FBC global '%s'",lv->file,lv->line,lv->name);fb_convert(lv,src,lv->etype);fb_op_u32(lv,FBC_STORE_GLOBAL,(unsigned)g);}return;}
    if(lv->kind==N_INDEX||lv->kind==N_FIELD)die("internal FBC lvalue emission order error");
    die("%s:%d: unsupported FBC assignment target",lv->file,lv->line);
}
static void fb_emit_call_stmt(Node *call){fb_call(call);if(call->etype&&call->etype->kind!=TY_VOID)fb_op(call,FBC_POP);}
static void fb_defer_run(Node *at){for(unsigned i=fb_ndefer;i>0;i--)fb_emit_call_stmt(fb_defers[i-1]);(void)at;}
static void fb_stmts(NList *l);
static void fb_stmt(Node *n){
    if(!n)return;
    Node *old=fb_cur_node;fb_cur_node=n;
    switch(n->kind){
    case N_IMPORT:case N_STRUCT:case N_ENUM:break;
    case N_VARDECL:case N_LETDECL:case N_CONSTDECL:{
        TypeRef *t=n->typeref?n->typeref:(n->left?n->left->etype:mktype(TY_INT,NULL,NULL));
        if(n->is_static){int g=(int)n->ival;if(g<0||g>=ngvars)die("%s:%d: invalid static global index",n->file,n->line);fb_bind_global(n->name,t,fb_global_from_native(g),n);break;}
        unsigned slot=fb_bind_local(n->name,t,n);if(n->left)fb_expr_as(n->left,t);else fb_op_u32(n,FBC_PUSH_CONST,fb_c_i32(0));fb_op_u16(n,FBC_STORE_LOCAL,slot);break;
    }
    case N_ASSIGN:if(n->left->kind==N_INDEX){fb_expr(n->left->left);fb_expr(n->left->right);fb_expr_as(n->right,n->left->etype);fb_op(n,FBC_ARRAY_SET);}else if(n->left->kind==N_FIELD){fb_expr(n->left->left);fb_expr_as(n->right,n->left->etype);fb_op(n,FBC_FIELD_SET);fb_u32(&fb_code,fb_type(n->left->left->etype));fb_u16(&fb_code,fb_field_id(n->left->left->etype,n->left->sval));}else {fb_expr(n->right);fb_store(n->left,n->right?n->right->etype:NULL);}break;
    case N_RETURN:if(n->left){fb_expr_as(n->left,fb_cur_fn->node->rettype);fb_defer_run(n);fb_op(n,FBC_RET);}else{fb_defer_run(n);fb_op(n,FBC_RET_VOID);}break;
    case N_EXPRSTMT:if(n->left&&n->left->kind==N_CALL)fb_emit_call_stmt(n->left);else {fb_expr(n->left);if(n->left&&n->left->etype&&n->left->etype->kind!=TY_VOID)fb_op(n,FBC_POP);}break;
    case N_ASSERT:{fb_expr(n->left);size_t ok=fb_jump_placeholder(n,FBC_JMP_IF_TRUE);fb_op(n,FBC_TRAP);fb_patch_jump(ok,fb_code.n);break;}
    case N_DEFER:if(fb_ndefer>=256)die("%s:%d: too many deferred calls",n->file,n->line);fb_defers[fb_ndefer++]=n->left;break;
    case N_IF:{size_t done=SIZE_MAX;fb_expr(n->cond);size_t next=fb_jump_placeholder(n,FBC_JMP_IF_FALSE);unsigned base=fb_nbind;fb_stmts(&n->body);fb_scope_leave(base);done=fb_jump_placeholder(n,FBC_JMP);fb_patch_jump(next,fb_code.n);for(int i=0;i<n->elifs.n;i++){fb_expr(n->elifs.d[i].cond);next=fb_jump_placeholder(n,FBC_JMP_IF_FALSE);base=fb_nbind;fb_stmts(&n->elifs.d[i].body);fb_scope_leave(base);size_t j=fb_jump_placeholder(n,FBC_JMP);fb_patch_jump(done,fb_code.n);done=j;fb_patch_jump(next,fb_code.n);}base=fb_nbind;fb_stmts(&n->else_body);fb_scope_leave(base);fb_patch_jump(done,fb_code.n);break;}
    case N_WHILE:{size_t start=fb_code.n;fb_expr(n->cond);size_t end=fb_jump_placeholder(n,FBC_JMP_IF_FALSE);if(fb_nloop>=256)die("loop nesting exceeds FBC limit");FLoop *l=&fb_loops[fb_nloop++];memset(l,0,sizeof *l);l->is_loop=1;l->continue_target=start;unsigned base=fb_nbind;fb_stmts(&n->body);fb_scope_leave(base);fb_branch(n,FBC_JMP,start);size_t done=fb_code.n;fb_patch_jump(end,done);fb_loop_patch(l->breaks,l->nb,done);fb_loop_pop();break;}
    case N_FOR:{unsigned base=fb_nbind;if(n->for_init)fb_stmt(n->for_init);size_t start=fb_code.n;fb_expr(n->cond);size_t end=fb_jump_placeholder(n,FBC_JMP_IF_FALSE);if(fb_nloop>=256)die("FBC loop nesting limit exceeded");FLoop *l=&fb_loops[fb_nloop++];memset(l,0,sizeof *l);l->is_loop=1;l->continue_target=SIZE_MAX;unsigned bodybase=fb_nbind;fb_stmts(&n->body);fb_scope_leave(bodybase);size_t post=fb_code.n;fb_loop_patch(l->continues,l->nc,post);if(n->for_post)fb_stmt(n->for_post);fb_branch(n,FBC_JMP,start);size_t done=fb_code.n;fb_patch_jump(end,done);fb_loop_patch(l->breaks,l->nb,done);fb_loop_pop();fb_scope_leave(base);break;}
    case N_BREAK:if(!fb_nloop)die("%s:%d: break outside loop or switch in FBC",n->file,n->line);fb_loop_add(&fb_loops[fb_nloop-1].breaks,&fb_loops[fb_nloop-1].nb,&fb_loops[fb_nloop-1].cb,fb_jump_placeholder(n,FBC_JMP));break;
    case N_CONTINUE:{int ix=(int)fb_nloop-1;while(ix>=0&&!fb_loops[ix].is_loop)ix--;if(ix<0)die("%s:%d: continue outside loop in FBC",n->file,n->line);FLoop *l=&fb_loops[ix];size_t j=fb_jump_placeholder(n,FBC_JMP);if(l->continue_target!=SIZE_MAX)fb_patch_jump(j,l->continue_target);else fb_loop_add(&l->continues,&l->nc,&l->cc,j);break;}
    case N_SWITCH:{
        if(!n->cases.n){fb_expr(n->cond);fb_op(n,FBC_POP);break;}
        unsigned temp=fb_bind_local("$switch",n->cond->etype,n);fb_expr(n->cond);fb_op_u16(n,FBC_STORE_LOCAL,temp);
        size_t *tests=calloc((size_t)n->cases.n,sizeof(size_t));size_t *body=calloc((size_t)n->cases.n,sizeof(size_t));if(!tests||!body)die("out of memory lowering FBC switch");
        int default_ix=-1;for(int i=0;i<n->cases.n;i++){if(n->cases.d[i].is_default){default_ix=i;continue;}fb_op_u16(n,FBC_LOAD_LOCAL,temp);fb_op_u32(n,FBC_PUSH_CONST,fb_c_i32((int32_t)n->cases.d[i].value_const));fb_op(n,FBC_I32_EQ);tests[i]=fb_jump_placeholder(n,FBC_JMP_IF_TRUE);}
        size_t no=fb_jump_placeholder(n,FBC_JMP);
        if(fb_nloop>=256)die("FBC switch nesting limit exceeded");
        FLoop *l=&fb_loops[fb_nloop++];memset(l,0,sizeof *l);l->is_loop=0;
        unsigned fallbase=fb_nfall;
        for(int i=0;i<n->cases.n;i++){
            body[i]=fb_code.n;
            for(unsigned p=fallbase;p<fb_nfall;p++)fb_patch_jump(fb_fall[p],body[i]);
            fb_nfall=fallbase;
            unsigned scope=fb_nbind;for(int j=0;j<n->cases.d[i].body.n;j++)fb_stmt(n->cases.d[i].body.d[j]);fb_scope_leave(scope);
            if(!n->cases.d[i].body.n||n->cases.d[i].body.d[n->cases.d[i].body.n-1]->kind!=N_FALLTHROUGH)
                fb_loop_add(&l->breaks,&l->nb,&l->cb,fb_jump_placeholder(n,FBC_JMP));
        }
        size_t done=fb_code.n;fb_patch_jump(no,default_ix<0?done:body[default_ix]);
        for(int i=0;i<n->cases.n;i++)if(!n->cases.d[i].is_default)fb_patch_jump(tests[i],body[i]);
        fb_loop_patch(l->breaks,l->nb,done);fb_loop_pop();fb_nfall=fallbase;free(tests);free(body);break;
    }
    case N_FALLTHROUGH:{if(fb_nfall>=4096)die("too many FBC switch fallthroughs");fb_fall[fb_nfall++]=fb_jump_placeholder(n,FBC_JMP);break;}
    default:die("%s:%d: FBC statement codegen does not support AST kind %d",n->file,n->line,n->kind);
    }
    fb_cur_node=old;
}
static void fb_stmts(NList *l){for(int i=0;i<l->n;i++)fb_stmt(l->d[i]);}

static void fb_collect_types(void){
    for(int i=0;i<fb_prog->body.n;i++){Node *n=fb_prog->body.d[i];if(n->kind==N_FUNC){fb_type(n->rettype);for(int j=0;j<n->params.n;j++)fb_type(n->params.d[j].type);}}
    for(int i=0;i<ngvars;i++)fb_type(gvars[i].type);
}
static void fb_emit_types(void){
    fb_u32(&fb_types,fb_nty);
    for(unsigned i=0;i<fb_nty;i++){TypeRef *t=fb_ty[i].t;FBuf r={0};unsigned kind=t->kind==TY_STRUCT?FBC_T_STRUCT:t->kind==TY_ENUM?FBC_T_ENUM:t->kind==TY_ARRAY?FBC_T_ARRAY:FBC_T_PTR;unsigned fields=0;StructInfo *si=NULL;if(t->kind==TY_STRUCT&&t->name)si=find_struct(t->name);if(si)fields=(unsigned)si->nfields;
        fb_u8(&r,kind);fb_u8(&r,t->optional?1:0);fb_u16(&r,fields);fb_u32(&r,fb_string(t->name?t->name:""));fb_u32(&r,t->elem?fb_type(t->elem):FBC_T_VOID);
        for(unsigned j=0;j<fields;j++){fb_u32(&r,fb_string(si->fields[j].name));fb_u32(&r,fb_type(si->fields[j].type));}
        fb_u32(&fb_types,(uint32_t)r.n);fb_bytes(&fb_types,r.p,r.n);free(r.p);
    }
}
static void fb_emit_strings(void){fb_u32(&fb_strings,fb_nstr);for(unsigned i=0;i<fb_nstr;i++){size_t n=strlen(fb_strs[i].s);if(n>UINT32_MAX)die("FBC string too long");fb_u32(&fb_strings,(uint32_t)n);fb_bytes(&fb_strings,fb_strs[i].s,n);}}
static void fb_emit_consts(void){fb_u32(&fb_consts,fb_ncon);for(unsigned i=0;i<fb_ncon;i++){FConst *c=&fb_cons[i];fb_u8(&fb_consts,c->kind);fb_u8(&fb_consts,c->flags);fb_u16(&fb_consts,c->len);fb_bytes(&fb_consts,c->data,c->len);while(fb_consts.n&3)fb_u8(&fb_consts,0);}}
static void fb_emit_imports(void){fb_u32(&fb_imports,fb_nimp);for(unsigned i=0;i<fb_nimp;i++){FImport *x=&fb_imp[i];FBuf r={0};unsigned sid=fb_string(x->name);fb_u32(&r,sid);fb_u32(&r,x->result);fb_u8(&r,1);fb_u8(&r,x->argc);fb_u16(&r,0);for(unsigned j=0;j<x->argc;j++)fb_u32(&r,x->args[j]);fb_u32(&fb_imports,(uint32_t)r.n);fb_bytes(&fb_imports,r.p,r.n);free(r.p);}}
static unsigned fb_global_init_const(GVar *g){
    if(!g->has_init)return FBC_NO_INDEX;
    TypeRef *t=g->type;
    if(t&&t->kind==TY_STR&&g->sidx1){int si=g->sidx1-1;if(si>=0&&si<nstr_lits)return fb_c_str(str_lits[si]);}
    if(t&&t->kind==TY_FLOAT)return fb_c_f32((float)g->dval);
    if(t&&t->kind==TY_DOUBLE)return fb_c_f64(g->dval);
    if(t&&t->kind==TY_LONG)return fb_c_i64(g->ival);
    if(t&&t->kind==TY_BOOL)return fb_c_bool((int)g->ival);
    if(t&&t->kind==TY_ARRAY)return FBC_NO_INDEX;
    return fb_c_i32((int32_t)g->ival);
}
static void fb_init_global_ids(void){unsigned id=0;for(int i=0;i<ngvars;i++){if(gvars[i].is_extern)fb_gid[i]=UINT_MAX;else fb_gid[i]=id++;}}
static void fb_emit_globals(void){unsigned count=0;for(int i=0;i<ngvars;i++)if(!gvars[i].is_extern)count++;fb_u32(&fb_globals,count);for(int i=0;i<ngvars;i++)if(!gvars[i].is_extern){FBuf r={0};fb_u32(&r,fb_string(gvars[i].name));fb_u32(&r,fb_type(gvars[i].type));fb_u32(&r,fb_global_init_const(&gvars[i]));fb_u32(&r,gvars[i].is_static?1:0);fb_u32(&fb_globals,(uint32_t)r.n);fb_bytes(&fb_globals,r.p,r.n);free(r.p);}}
static void fb_emit_funcs(void){fb_u32(&fb_funcs,fb_nfn);for(unsigned i=0;i<fb_nfn;i++){FFunc *f=&fb_fn[i];Node *n=f->node;FBuf r={0};fb_u32(&r,fb_string(n->fname));fb_u32(&r,(uint32_t)f->code_off);fb_u32(&r,(uint32_t)f->code_len);fb_u32(&r,fb_type(n->rettype));fb_u16(&r,(unsigned)n->params.n);fb_u16(&r,f->nslots-(unsigned)n->params.n);fb_u16(&r,f->max_stack);fb_u16(&r,0);for(unsigned j=0;j<f->nslots;j++)fb_u32(&r,f->slots[j]);fb_u32(&fb_funcs,(uint32_t)r.n);fb_bytes(&fb_funcs,r.p,r.n);free(r.p);}}
static void fb_emit_lines(void){fb_u32(&fb_lines,fb_nline);for(unsigned i=0;i<fb_nline;i++){fb_u32(&fb_lines,fb_line[i].off);fb_u32(&fb_lines,fb_line[i].file);fb_u32(&fb_lines,fb_line[i].line);fb_u32(&fb_lines,fb_line[i].col);}}
static void fb_section(FBuf *file,const char tag[4],FBuf *sec,size_t *entry){while(file->n&3)fb_u8(file,0);if(file->n>UINT32_MAX||sec->n>UINT32_MAX||sec->n>UINT32_MAX-file->n)die("FBC output exceeds the 4 GiB v1 container limit");memcpy(file->p+*entry,tag,4);fb_patch_u32(file,*entry+4,(uint32_t)file->n);fb_patch_u32(file,*entry+8,(uint32_t)sec->n);fb_bytes(file,sec->p,sec->n);*entry+=12;}
static void fbc_codegen(Node *p){
    fb_prog=p;fb_collect_types();fb_init_global_ids();
    for(int i=0;i<p->body.n;i++){Node *n=p->body.d[i];if(n->kind==N_FUNC&&!n->is_extern&&!n->is_generic){if(fb_nfn>=2048)die("FBC function table limit exceeded");fb_fn[fb_nfn++].node=n;}}
    for(unsigned fi=0;fi<fb_nfn;fi++){
        FFunc *f=&fb_fn[fi];Node *n=f->node;fb_cur_fn=f;fb_cur_node=n;fb_nbind=fb_nextslot=0;fb_ndefer=0;
        f->name=fb_string(n->fname);for(int j=0;j<n->params.n;j++)fb_bind_local(n->params.d[j].name,n->params.d[j].type,n);
        f->code_off=fb_code.n;fb_code_base=f->code_off;fb_stmts(&n->body);fb_defer_run(n);
        if(n->rettype&&n->rettype->kind==TY_VOID)fb_op(n,FBC_RET_VOID);else {fb_op_u32(n,FBC_PUSH_CONST,fb_c_i32(0));fb_op(n,FBC_RET);}
        f->code_len=fb_code.n-f->code_off;if(f->code_off>UINT32_MAX||f->code_len>UINT32_MAX)die("FBC function code exceeds the 4 GiB v1 limit");
        /* One byte per instruction is a safe upper bound for operand-stack
           depth. This keeps metadata bounded without pessimistically reserving
           thousands of slots for tiny/recursive functions. */
        f->max_stack=(unsigned)(f->code_len>UINT16_MAX?UINT16_MAX:f->code_len);if(!f->max_stack)f->max_stack=1;
    }
    fb_emit_types();fb_emit_imports();fb_emit_globals();fb_emit_funcs();fb_emit_lines();fb_emit_consts();fb_emit_strings();
    const unsigned nsec=8;FBuf file={0};fb_bytes(&file,"FBC\0",4);fb_u16(&file,FBC_MAJOR);fb_u16(&file,FBC_MINOR);fb_u32(&file,0);fb_u16(&file,nsec);fb_u16(&file,0);size_t dir=file.n;fb_need(&file,nsec*12);memset(file.p+file.n,0,nsec*12);file.n+=nsec*12;size_t ent=dir;
    fb_section(&file,"STRS",&fb_strings,&ent);fb_section(&file,"CONS",&fb_consts,&ent);fb_section(&file,"TYPE",&fb_types,&ent);fb_section(&file,"IMPT",&fb_imports,&ent);fb_section(&file,"GLOB",&fb_globals,&ent);fb_section(&file,"FUNC",&fb_funcs,&ent);fb_section(&file,"CODE",&fb_code,&ent);fb_section(&file,"LINE",&fb_lines,&ent);
    if(file.n>UINT32_MAX)die("FBC output exceeds 4 GiB");
    fb_patch_u32(&file,8,(uint32_t)file.n);
    free(out_buf);out_buf=(char*)file.p;out_len=file.n;out_cap=file.cap;
}
