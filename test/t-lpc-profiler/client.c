mixed invoke(string action, mixed options)
{
    return lpc_profiler(action, options);
}

mixed invoke_without_options(string action)
{
    return lpc_profiler(action);
}
