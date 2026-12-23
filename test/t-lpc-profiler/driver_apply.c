void create()
{
    int started = rusage()[0];
    int value = 1;

    while (rusage()[0] - started < 3)
        for (int i = 0; i < 10000; i++)
            value = (value * 33 + i) & 0x7fffffff;
}

static int hidden()
{
    return 1;
}
