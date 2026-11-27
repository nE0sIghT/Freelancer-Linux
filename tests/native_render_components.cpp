#include "dacom.h"
#include "dacom_iids.h"
#include "PartName.h"
#include "linux_port/module_loader.h"
#include "linux_port/win32_fp.h"
#include "alchemy_math.h"
#include "d3dx8tex.h"
#include <cfenv>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>

static unsigned checks;
static void require(bool condition,const char* message)
{
    ++checks;
    if (!condition) { std::fprintf(stderr,"render components: %s\n",message); std::abort(); }
}
static int __cdecl count_factory(IDAComponent*,const char*,void*,void* context)
{
    ++*static_cast<unsigned*>(context); return 1;
}

static void check_alchemy_factories(ICOManager* manager)
{
    const struct {
        const char* name;
        const char* iid;
    } factories[] = {
        {"FxBasicAppearance", Iids::FxNode},
        {"FxNode", Iids::FxNode},
        {"FxSphereEmitter", Iids::FxEmitter},
        {"FxRampSingle", Iids::RampSingle},
        {"FxNodeLibrary", Iids::FxNodeLibrary},
        {"FxEffectLibrary", Iids::FxEffectLibrary},
        {"FxNodePropertySet", Iids::FxNode},
    };
    for (const auto& factory : factories) {
        AGGDESC desc{sizeof(AGGDESC), factory.name};
        IDAComponent* component = nullptr;
        require(manager->CreateInstance(&desc, reinterpret_cast<void**>(&component)) == GR_OK &&
                component, factory.name);
        IDAComponent* facet = nullptr;
        require(component->QueryInterface(factory.iid, reinterpret_cast<void**>(&facet)) == GR_OK &&
                facet, factory.iid);
        facet->Release();
        require(component->Release() == 0, "release Alchemy factory instance");
    }
}

int main(int argc,char** argv)
{
    require(argc == 2,"module directory");
    const auto directory = std::filesystem::absolute(argv[1]);
    auto dacom = fl_port::load_module(directory/"libdacom.so");
    require(bool(dacom),"DACOM load");
    auto* manager = DACOM_Acquire();
    const auto config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + directory.string() +
        "\n[Libraries]\nReadFile.dll\nx86math.dll\nEngBase.dll\nsystem.dll\nluaprofile.dll\nThorn.dll\n"
        "RendComp.dll\nShading.dll\nflmaterials.dll\nalchemy.dll\nximage.dll\nDeformable2.dll\n";
    require(manager->SetINIConfig(config.c_str(),2) == GR_OK,"real component module initialization");
    check_alchemy_factories(manager);
    for (const char* name:{"VMeshLibrary","TextureLibrary","MaterialLibrary","HUDIconMaterial","BigImage","Deformable"}) {
        unsigned count = 0;
        require(manager->EnumerateComponents(name,count_factory,&count) == GR_OK && count,
                name);
    }
    require(DeformPartStem("/tmp/game.v1/characters/pilot.dfm") == "pilot",
            "Linux asset paths select the skeleton by leaf name");
    require(DeformPartStem(R"(DATA\CHARACTERS\pilot.dfm)") == "pilot",
            "Windows asset paths select the same skeleton");
    require(DeformPartStem("pilot.skin.dfm") == "pilot",
            "archive-local names use the first extension separator");
    require(DeformPartStem("pilot") == "pilot",
            "archive-local names without an extension keep the full leaf");
    const auto control = _control87(0,0);
    unsigned mxcsrBefore, mxcsrAfter;
    __asm__ __volatile__("stmxcsr %0" : "=m"(mxcsrBefore));
    for (unsigned mode:{_RC_NEAR,_RC_DOWN,_RC_UP,_RC_CHOP}) {
        _control87(mode,_MCW_RC);
        for (const auto input:{3.75,-3.75,0.,-0.}) {
            const auto expected = input == 3.75 ? 3 : (input == -3.75 ? -3 : 0);
            require(AlchemyImpl::ConvertAlchemyFpuInteger(input) == expected,"real Alchemy truncation");
            require((_control87(0,0)&_MCW_RC) == mode,"rounding mode restored");
        }
        std::feclearexcept(FE_ALL_EXCEPT);
        require(AlchemyImpl::ConvertAlchemyFpuInteger(std::numeric_limits<double>::infinity()) ==
                std::numeric_limits<std::int64_t>::min(),"x87 integer indefinite");
        require(std::fetestexcept(FE_INVALID) != 0,"x87 invalid flag preserved");
        require((_control87(0,0)&_MCW_RC) == mode,"invalid conversion restores rounding");
        std::feclearexcept(FE_ALL_EXCEPT);
        require(AlchemyImpl::ConvertAlchemyFpuInteger(-0x1p63) ==
                std::numeric_limits<std::int64_t>::min() && !std::fetestexcept(FE_INVALID),"valid int64 lower boundary");
    }
    std::feclearexcept(FE_ALL_EXCEPT);
    _control87(control,_MCW_RC);
    __asm__ __volatile__("stmxcsr %0" : "=m"(mxcsrAfter));
    require(mxcsrAfter == mxcsrBefore,"conversion leaves SSE state untouched");
    require(manager->Shutdown() == GR_OK,"real component shutdown");
    fl_port::unload_module(*dacom);
    std::printf("native render components: %u checks passed\n",checks);
}
