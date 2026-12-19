#pragma once

#include "Settings.h"

// CBPC support: reads CBPC's config files (CBPConfig*.txt), writes changed values back,
// and tells CBPC to reload ("cbpc reload"). The untouched files are backed up first,
// and the sliders always work from those originals, so changes never pile up.
namespace Cbpc
{
    struct Line
    {
        std::string        raw;      // original text (used as-is for comments / unknown lines)
        std::string        key;      // "ExtraBreast1L.stiffness"
        std::string        node;     // "ExtraBreast1L"
        std::string        param;    // "stiffness"
        std::vector<float> values;   // usually 1 or 2 numbers (weight 100 / weight 0)
        Part               part = Part::Other;
        bool               isValue = false;
    };

    struct Param
    {
        std::string name;
        int         count = 0;      // how many nodes use it
        float       sample = 0.0f;  // first value found (for showing "file: ...")
        bool        allZero = true;
    };

    struct PartInfo
    {
        std::vector<std::string> nodes;
        std::vector<Param>       params;
    };

    struct File
    {
        std::string                       name;  // "CBPConfig_3b.txt"
        std::filesystem::path             path;  // the live file CBPC reads
        std::vector<Line>                 lines; // from the original (backup if one exists)
        std::array<PartInfo, kPartCount>  parts{};
        bool                              crlf = false;
    };

    std::string Key(const std::string& a_file, Part a_part, const std::string& a_param);

    std::vector<std::shared_ptr<File>> LoadAll();

    // Writes the file with the tuning applied. Returns how many numbers changed (or -1 on error).
    int  Write(const File& a_file, const CbpcTunes& a_tunes);
    bool Restore(const File& a_file);  // puts the original back
    bool HasBackup(const File& a_file);

    void ReloadInGame();  // runs "cbpc reload" (main thread only)

    const char* Describe(std::string_view a_param);  // help text for known parameters
}
