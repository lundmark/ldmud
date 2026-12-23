int profile_sefun(int milliseconds)
{
    int value = 1;
    int started = rusage()[0];

    while (rusage()[0] - started < milliseconds)
        for (int i = 0; i < 10000; i++)
            value = (value * 33 + i) & 0x7fffffff;
    return value;
}
