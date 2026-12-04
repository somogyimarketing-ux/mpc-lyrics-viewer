// Loads the native Lyrics Viewer DLL like a host, picks files, and prints what the
// MPC screen would show for each font size. Checks that both columns are filled.
//   screen_test <plugin.dll> <plugin folder>
#include "mpc_vst2_abi.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>

static int fails = 0, checks = 0, updates = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)

static VstIntPtr host(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float)
{
    if (op == audioMasterVersion) return 2400;
    if (op == audioMasterUpdateDisplay) ++updates;
    return 0;
}

static AEffect* fx;
static std::string text(int i)
{
    char buf[256] = {0};
    fx->dispatcher(fx, effGetParamDisplay, i, 0, buf, 0);
    return buf;
}
static void wait() { Sleep(400); }

static const int kVis[3] = { 32, 24, 18 };
static const char* kFont[3] = { "Small", "Medium", "Large" };

static void screen(int font)
{
    int half = kVis[font] / 2;
    std::printf("\n--- %s: FILE [%s]  SCROLL [%s] ---\n", kFont[font], text(3).c_str(), text(4).c_str());
    for (int r = 0; r < half; ++r)
        std::printf("|%-31s|  |%-31s|\n", text(5 + r).c_str(), text(5 + half + r).c_str());
}

int main(int argc, char** argv)
{
    if (argc < 3) return 2;
    std::string dir = std::string(argv[2]) + "/Content/Lyrics/";
    std::string song;
    for (int i = 1; i <= 80; ++i)
        song += "Line " + std::to_string(i) + (i % 4 == 0 ? " is a longer line that needs to wrap onto the next row\n" : "\n");
    FILE* f = std::fopen((dir + "Test Song.txt").c_str(), "wb");
    std::fwrite(song.data(), 1, song.size(), f);
    std::fclose(f);
    const char* acc = "\xC3\x81rv\xC3\xADzt\xC5\xB1r\xC5\x91 t\xC3\xBCk\xC3\xB6rf\xC3\xBAr\xC3\xB3g\xC3\xA9p\n";
    f = std::fopen((dir + "Accents.txt").c_str(), "wb");
    std::fwrite(acc, 1, std::strlen(acc), f);
    std::fclose(f);

    SetEnvironmentVariableA("MPC_PLUGIN_FOLDER", argv[2]);
    HMODULE h = LoadLibraryA(argv[1]);
    if (!h) { std::printf("cannot load\n"); return 2; }
    auto entry = (AEffect* (*)(audioMasterCallback))GetProcAddress(h, "VSTPluginMain");
    fx = entry(host);
    fx->dispatcher(fx, effOpen, 0, 0, nullptr, 0);
    fx->dispatcher(fx, effMainsChanged, 0, 1, nullptr, 0);

    std::printf("Files: ");
    for (int r = 0; r < 4; ++r) std::printf("[%s] ", text(37 + r).c_str());
    std::printf("\n");
    CHECK(text(37) == "Accents");
    CHECK(text(39) == "Test Song");
    CHECK(text(5) == "Pick a file on the FILES page.");

    // Pick file 3 (Test Song): File value (3-1)/999
    fx->setParameter(fx, 1, 2.0f / 999.0f);
    wait();
    CHECK(text(3) == "Test Song");
    CHECK(updates > 0);

    for (int font = 0; font < 3; ++font)
    {
        fx->setParameter(fx, 0, font / 2.0f);
        wait();
        screen(font);
        int vis = kVis[font];
        CHECK(!text(5 + vis / 2).empty());         // right column, first row
        CHECK(!text(5 + vis - 1).empty());         // right column, last row
        if (vis < 32) CHECK(text(5 + vis).empty());
        char want[64];
        std::snprintf(want, sizeof want, "1-%d of 100", vis);
        CHECK(text(4) == want);
    }
    for (int i = 0; i < 100; ++i) CHECK(std::strlen(text(5 + (i % 18)).c_str()) <= 31);

    // Scroll to the end with Large
    fx->setParameter(fx, 2, 1.0f);
    wait();
    CHECK(text(4) == "83-100 of 100");
    screen(2);

    // Save, then restore into a new instance
    void* chunk = nullptr;
    VstIntPtr size = fx->dispatcher(fx, effGetChunk, 0, 0, &chunk, 0);
    std::string saved((const char*)chunk, (size_t)size);
    AEffect* fx2 = entry(host);
    fx2->dispatcher(fx2, effSetChunk, 0, (VstIntPtr)saved.size(), (void*)saved.data(), 0);
    AEffect* keep = fx; fx = fx2;
    wait();
    CHECK(text(3) == "Test Song");
    CHECK(text(4) == "83-100 of 100");
    fx2->dispatcher(fx2, effClose, 0, 0, nullptr, 0);
    fx = keep;

    // Accents
    fx->setParameter(fx, 1, 0.0f);
    wait();
    fx->setParameter(fx, 0, 0.0f);
    wait();
    CHECK(text(5) == "Arvizturo tukorfurogep");

    // More than 128 files: 199 extra files sort after the 3 others, so "Zz File 199" is file 202
    char nm[64];
    for (int i = 1; i <= 199; ++i)
    {
        std::snprintf(nm, sizeof nm, "Zz File %03d.txt", i);
        f = std::fopen((dir + nm).c_str(), "wb");
        std::fwrite("x\n", 1, 2, f);
        std::fclose(f);
    }
    Sleep(2600);                                   // the plugin re-reads the folder every 2 s
    fx->setParameter(fx, 1, 201.0f / 999.0f);
    wait();
    std::printf("\nFile 202: [%s]  FILES row: [%s]\n", text(3).c_str(), text(37 + 201 % 24).c_str());
    CHECK(text(3) == "Zz File 199");
    CHECK(text(37 + 201 % 24) == "Zz File 199");
    for (int i = 1; i <= 199; ++i)
    {
        std::snprintf(nm, sizeof nm, "Zz File %03d.txt", i);
        std::remove((dir + nm).c_str());
    }

    fx->dispatcher(fx, effClose, 0, 0, nullptr, 0);
    std::remove((dir + "Test Song.txt").c_str());
    std::remove((dir + "Accents.txt").c_str());
    std::printf("\n%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
