int start(object victim)
{
    return shadow(victim);
}

int replacement_burn(int milliseconds)
{
    int started = rusage()[0];
    int value = 1;

    while (rusage()[0] - started < milliseconds)
        for (int i = 0; i < 10000; i++)
            value = (value * 33 + i) & 0x7fffffff;
    return value;
}
