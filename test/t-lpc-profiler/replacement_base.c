int replacement_burn(int milliseconds)
{
    int value = 7;
    int started = rusage()[0];

    while (rusage()[0] - started < milliseconds)
        for (int i = 0; i < 10000; i++)
            value = (value * 17 + i) & 0x7fffffff;
    return value;
}
