#include "ids_rdl.h"
#include "ids_strings.h"
#include "common_text_internal.h"
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void check(bool condition, const char* label) {
    if (!condition) throw std::runtime_error(label);
    std::printf("OK %s\n",label);
}
std::wstring text(const RenderDisplayList& list) {
    std::wstring result;
    for (auto* cell=list.NodeList->Next;cell!=list.NodeList;cell=cell->Next) {
        if (const auto* node=cell->Node->operator const TextNode*()) result+=node->get_text();
        else if (const auto* node=cell->Node->operator const TextPtrNode*())
            result.append(node->get_text(),node->get_text_length());
    }
    return result;
}
}
int main(int argc,char** argv) try {
    check(argc==2,"resource fixture argument");
    RenderDisplayList xml;
    const std::wstring document=L"<RDL><TEXT>Ω🚀</TEXT></RDL>";
    AppendTextMaybeXmlRdl(document.data(),document.size(),xml,false);
    check(text(xml)==L"Ω🚀","native wide XML is encoded as UTF16 before parsing");
    auto module=LoadLibraryExA(argv[1],nullptr,LOAD_LIBRARY_AS_DATAFILE);
    check(module!=nullptr,"load data-only resource fixture");
    const unsigned base=RegisterIdsResourceModule(module);
    RenderDisplayList plain,supplementary,raw;
    check(LoadIdsIntoRdl(base|1,plain) && text(plain)==L"Alpha","STRINGTABLE to actual RDL text");
    check(LoadIdsIntoRdl(base|4095,supplementary) && text(supplementary)==L"Last 🚀",
          "STRINGTABLE surrogate pair decoded to native scalar");
    check(LoadIdsIntoRdl(base|77,raw) && text(raw)==L"Ω","BOM-prefixed resource XML becomes actual text");
    RenderDisplayList malformed;
    check(!LoadIdsIntoRdl(base|15952,malformed) && malformed.Count==0,
          "malformed counted string is rejected without partial nodes");
    RenderDisplayList empty;
    check(LoadIdsIntoRdl(base|2,empty) && empty.Count==0,"empty STRINGTABLE entry remains a valid resource");
    check(FreeLibrary(module),"release resource storage before rendering plain RDL");
    std::vector<std::wstring> churn(1000,L"overwrite temporary decoded strings");
    check(text(plain)==L"Alpha" && text(supplementary)==L"Last 🚀" && text(raw)==L"Ω",
          "RDL owns converted text after resource unload and decoder destruction");
    RenderDisplayList fallback;
    const std::wstring literal=L"not XML: Ω\r\n🚀";
    AppendTextMaybeXmlRdl(literal.data(),literal.size(),fallback,false);
    check(text(fallback)==L"not XML: Ω🚀","plain fallback retains native text and line splitting");
    return 0;
} catch (const std::exception& failure) {
    std::fprintf(stderr,"Client RDL: %s\n",failure.what());
    return 1;
}
