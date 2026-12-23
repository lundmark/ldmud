inherit "replacement_base";

void replace_now()
{
    replace_program("replacement_base");
}

int before_replace(int milliseconds)
{
    return replacement_burn(milliseconds);
}
