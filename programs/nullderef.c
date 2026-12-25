int main(void)
{
    volatile int *address = (volatile int *)0;
    return *address;
}
