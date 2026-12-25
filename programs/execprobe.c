typedef struct merlin_int_array {
    unsigned int length;
    unsigned int type;
    int values[16];
} merlin_int_array;

extern int user_sys_exec(merlin_int_array *path, int path_length);

int main(void)
{
    merlin_int_array path;
    static const char target[] = "hello.xf";
    unsigned int i;

    path.length = 16;
    path.type = 0;
    for (i = 0; target[i] != '\0'; i++) {
        path.values[i] = target[i];
    }
    user_sys_exec(&path, (int)i);
    return 99;
}
