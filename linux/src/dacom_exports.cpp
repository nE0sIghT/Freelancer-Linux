// Native equivalent of dacom.def's `stricmp = DacomStricmp` export alias.
extern "C" int DacomStricmp(const char*, const char*);
extern "C" int stricmp(const char* left, const char* right)
{
    return DacomStricmp(left, right);
}
