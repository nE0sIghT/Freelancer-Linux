// Links actual Common/IVP, DALib and bundled zlib shared libraries.
#include "common_id.h"
#include "common_cobject.h"
#include <memory>
#include <fstream>
#include "common_newchar.h"
#include "common_misc.h"
#include "common_weighted_vector.h"
#include "md5hash.h"
#include "CDPNetCodec.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <unistd.h>

static int Checks, Failures;
#define CHECK(expr) do { ++Checks; if (!(expr)) { \
    std::fprintf(stderr,"line %d: %s\n",__LINE__,#expr); ++Failures; } } while (0)
int main()
{
    std::srand(1);
    CHECK(std::rand() == 41);
    CHECK(std::rand() == 18467);
    CHECK(std::rand() == 6334);
    int otherThread = 0;
    std::thread worker([&] { otherThread = std::rand(); });
    worker.join();
    CHECK(otherThread == 41);
    CHECK(std::rand() == 26500);
    std::srand(1);
    for (unsigned i = 0; i < 32; ++i)
    {
        const Vector sample = random_inside_box(1.f, 1.f, 1.f);
        CHECK(sample.x >= 0.f && sample.x < 1.f);
        CHECK(sample.y >= 0.f && sample.y < 1.f);
        CHECK(sample.z >= 0.f && sample.z < 1.f);
    }
    // Real host objects must allocate enough space for their STL members even
    // when old unsigned padding arithmetic would wrap sizeof back to retail.
    for (unsigned i = 0; i < 32; ++i)
    {
        auto root = std::make_unique<Archetype::Root>();
        CHECK(root->PhyParts.empty());
        PhyArch::Part part;
        part.ExtentsMin = Vector{0,0,0}; part.ExtentsMax = Vector{1,1,1};
        root->PhyParts.insert(std::make_pair(i,part));
        auto copied = root->PhyParts;
        root->PhyParts.clear();
        CHECK(root->PhyParts.empty() && copied.size() == 1 && copied.find(i) != copied.end());
        auto simple = std::make_unique<CLoot>();
        CHECK(simple->AttachedDamageObjs.empty());
        CacheString key{"fixture"};
        simple->AttachedDamageObjs.insert(key);
        auto damaged = simple->AttachedDamageObjs;
        simple->AttachedDamageObjs.clear();
        CHECK(damaged.size() == 1 && damaged.find(key) != damaged.end());
        CHECK(simple->CachedRadius == -1.f && simple->TypeBits == 0x10000000);
    }
    const weighted_vector<unsigned int> encounterFactions(
        std::vector<unsigned int>{101, 202});
    unsigned firstFactionDraws = 0;
    std::srand(17);
    for (unsigned draw = 0; draw < 128; ++draw)
    {
        const auto* chosen = encounterFactions.Pick();
        CHECK(chosen == &encounterFactions.Items[0] ||
              chosen == &encounterFactions.Items[1]);
        firstFactionDraws += chosen == &encounterFactions.Items[0];
    }
    CHECK(firstFactionDraws > 32 && firstFactionDraws < 96);
    CHECK(CreateID("li01") != 0);
    CHECK(CreateID("li01") == CreateID("Li01"));
    CHECK(GetSphereIntersectVol(10.f,1.f,1.f) == 0.f);
    CHECK(std::fabs(GetSphereIntersectVol(0.f,0.5f,1.f) - 0.5235988f) < 0.00001f);
    MD5Hash empty;
    CHECK(empty.CalcValue());
    CHECK(std::strcmp(empty.AsString(),"d98c1dd4-04b2008f-980980e9-7e42f8ec") == 0);
    MD5Hash abc;
    char input[] = "abc";
    CHECK(abc.AddData(input,3));
    CHECK(abc.CalcValue());
    CHECK(std::strcmp(abc.AsString(),"98500190-b04fd23c-7d3f96d6-727fe128") == 0);
    MD5Hash parsed;
    parsed.FromString("98500190-b04fd23c-7d3f96d6-727fe128");
    CHECK(parsed.Compare(abc) && !parsed.Compare(empty));
    CHECK(std::strcmp(zlibVersion(),ZLIB_VERSION) == 0);
    CHECK(crc32(0,reinterpret_cast<const Bytef*>(input),3) == 0x352441c2ul);

    CDPNetCodec codec;
    std::array<unsigned char, 4096> original{}, compressed{}, decoded{};
    for (unsigned i = 0; i < original.size(); ++i) original[i] = i % 17;
    for (int pass = 0; pass < 3; ++pass)
    {
        CHECK(codec.Compress(original.data(),original.size(),compressed.data(),compressed.size()));
        const auto size = codec.GetLastCompressedSize();
        CHECK(size > 0 && size < original.size());
        CHECK(codec.Decompress(compressed.data(),size,decoded.data(),decoded.size()));
        CHECK(codec.GetLastDecompressedSize() == original.size() && decoded == original);
        CHECK(!codec.Decompress(compressed.data(),size,decoded.data(),1));
    }
    compressed.fill(0);
    CHECK(!codec.Decompress(compressed.data(),16,decoded.data(),decoded.size()));
    CHECK(!codec.Compress(original.data(),16,compressed.data(),compressed.size()));

    char temporary[] = "/tmp/fl-common-XXXXXX";
    CHECK(mkdtemp(temporary));
    const auto ai = std::filesystem::path(temporary)/"aI";
    std::filesystem::create_directory(ai);
    {
        std::ofstream graph(ai/"sTaTe_GrApH.dB");
        graph << "state_graph_count 1\nbehavior_count 21\nFIXTURE LEADER\n";
        for (int row=0; row<21; ++row)
            for (int col=0; col<21; ++col) graph << (row == col ? "1 " : "0 ");
    }
    const auto graphPath = std::string(temporary)+"/AI\\STATE_GRAPH.DB";
    pub::StateGraph::LoadFromFile(graphPath.c_str());
    const int graphId = pub::StateGraph::get_state_graph("fixture",pub::StateGraph::LEADER);
    CHECK(graphId == 0);
    if (graphId == 0) {
        const auto* graph = pub::StateGraph::get_state_graph_internal(graphId);
        CHECK(graph && graph->Weights[0][0] == 1.f && graph->Weights[0][1] == 0.f &&
              graph->Weights[20][20] == 1.f);
    }
    pub::StateGraph::Free();
    CHECK(setenv("XDG_STATE_HOME",temporary,1) == 0);
    char path[260]{};
    CHECK(GetUserDataPath(path));
    CHECK(std::filesystem::path(path) == std::filesystem::path(temporary)/"freelancer");
    CHECK(std::filesystem::is_directory(path));
    std::filesystem::remove_all(temporary);
    std::printf("checks=%d failures=%d\n",Checks,Failures);
    return Failures ? 1 : 0;
}
