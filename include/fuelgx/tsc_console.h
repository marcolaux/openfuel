// fuelgx/tsc_console.h
//
// Portable C++17 reimplementation of Zouna's Console_Z (0x0069A590) and ConsoleInterp_Z (0x007C2110 / 0x007C2340)
// .tsc script interpreter and boot command registry (Stage E3.4).
// Built with -std=c++17 -Wall -Wextra -fno-exceptions -fno-rtti.

#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "fuelgx/vita_platform.h"

namespace fuelgx
{
namespace console
{

inline constexpr uint32_t kMaxCommandArgs = 32;
inline constexpr uint32_t kMaxScriptDepth = 16;

// Zouna Name_Z::GetID (0x00669160): case-insensitive CRC32 (poly 0x04C11DB7, ASCII lowercase fold).
uint32_t HashCommandName(const char* name);

// Extracts the uppercase/digit acronym (max 15 chars) that Console_Z::AddCommand (0x0069A400) auto-registers
// as a shorthand alias (e.g. "AddJoyStick" -> "AJS", "BSouRCe" -> "BSRC", "DisableAssert" -> "DA").
std::string ExtractCommandAcronym(const char* name);

// Parses a numeric token using Console_Z's 0x0069AC50 rules (optional '-', digits, single '.', optional 'f' after '.').
bool ParseZounaFloat(const char* token, float* outVal);

struct CommandArg
{
    std::string text;
    float floatVal = 0.0f;
    bool isNumeric = false;
};

struct BigFileRecord
{
    std::string logicalName;  // e.g. "DATAS\\FONTES"
    std::string dpcPath;      // normalized with .DPC extension, e.g. "DATAS/FONTES.DPC"
    bool streamed = false;    // true for OpenBFS, false for OpenBF/ForceBF
    bool existsInVfs = false; // resolved via platform::Vfs::FileExists
    bool closed = false;
};

struct LevelDef
{
    std::string name;
    std::string shortName;
    bool inMaster = false;
    bool streamed = false;
    int descriptionId = 0;
    std::string loadingDpc;
    std::string loadingPath;
};

struct VehicleDef
{
    std::string meshId;
    std::string category;
    std::string roadType;
    int variant = 0;
    std::string locKey;
    int price = 0;
    int unlockTier = 0;
    std::string vehicleClass;
    std::string dynName;
    std::string skelName;
    std::string pilotSkin;
    std::string gpsType;
    std::vector<std::string> colors;
};

struct BootState
{
    std::string gameTscFolder;
    std::string gameTscProfile;
    std::string bfMode;       // "Read" / "Write"
    std::string bfPath;
    std::string dbPath;
    std::string dfPath;
    std::string job;
    std::string language;
    std::string loadingLevel;
    std::string playLevel;
    std::string activeBigFile;
    uint32_t randomSeed = 0;
    float loadingStep = 0.0f;
    float timeFactor = 1.0f;
    bool networkStarted = false;
    bool gameMgrInitialized = false;
    bool emptySaveInitialized = false;
    bool consoleDisabled = false;
    bool moviesDisabled = false;
    bool vsyncEnabled = true;
    bool bloomEnabled = true;
    bool exitRequested = false;
    bool paused = false;

    std::vector<int> joysticks;
    std::vector<BigFileRecord> bigFiles;
    std::vector<std::string> fonts;
    std::vector<std::string> objectLibs;
    std::vector<std::string> materialLibs;
    std::vector<std::string> sysRtcs;
    std::vector<std::string> levelMenus;
    std::vector<std::string> levels;
    std::vector<LevelDef> levelDefs;
    std::vector<VehicleDef> vehicleDefs;
    std::vector<std::string> characters;
    std::vector<std::string> languages;
    std::unordered_map<std::string, std::string> parameters;
    std::unordered_map<std::string, std::string> defines;
};

struct ConsoleStats
{
    uint32_t scriptsExecuted = 0;
    uint32_t linesProcessed = 0;
    uint32_t commandsExecuted = 0;
    uint32_t knownCommandsExecuted = 0;
    uint32_t directivesExecuted = 0;
    uint32_t skippedInactiveCommands = 0;
    uint32_t unknownCommandExecutions = 0;
    uint32_t fatalErrors = 0;
    uint32_t maxScriptDepthReached = 0;

    std::vector<std::string> scriptOrder;
    std::unordered_map<std::string, uint32_t> unknownCommands;
    std::vector<std::string> errorMessages;
};

class Console;
using CommandFn = bool (*)(Console& console, const std::vector<CommandArg>& args, void* userData);

class Console
{
public:
    explicit Console(platform::Vfs* vfs = nullptr);

    void SetVfs(platform::Vfs* vfs) { vfs_ = vfs; }
    platform::Vfs* GetVfs() const { return vfs_; }

    // Registers built-in Zouna engine commands (0x0068A9C0, 0x00633450, 0x00693F40, 0x0076FFE0, 0x007A7F00, 0x00546480)
    // and default retail PC symbols (_MASTER, _BIGFILE, _PC per 0x0068ED90 and 0x0081CDB0).
    void InitializeDefaults();

    // Clears execution stats, boot state, conditional stack, and script stack (keeps registered commands).
    void ResetSession();

    // Registers a command handler by full name and auto-computed uppercase+digit acronym (0x0069A400).
    void RegisterCommand(const char* name, CommandFn fn, void* userData = nullptr);

    // Preprocessor symbol flag table (case-insensitive, matching 0x0069AD20 / 0x0069AE10 / 0x0069AD70).
    void SetFlag(const char* symbol);
    void UnsetFlag(const char* symbol);
    bool HasFlag(const char* symbol) const;
    const std::vector<std::string>& Flags() const { return flags_; }

    // Executes a single command line, splitting on unquoted ';' (Console_Z::InterpCommandLine 0x0069AB70).
    bool ExecuteCommandLine(const char* line);

    // Executes one tokenized command (Console_Z::InterpCommand 0x0069A590).
    bool ExecuteCommand(const char* commandLine);

    // Executes a .tsc script from Vfs with optional %1..%N positional arguments (BSource / Source).
    bool ExecuteScript(const char* virtualPath, const std::vector<std::string>& scriptArgs = {});

    // Executes an in-memory .tsc script buffer (used for host unit tests and synthetic scripts).
    bool ExecuteScriptBuffer(const char* virtualName, const std::string& content,
                             const std::vector<std::string>& scriptArgs = {});

    // A script that exists is then sourced without being read: for one whose commands all do nothing here. One name.
    void SkipScript(const char* virtualPath);

    // Records a fatal error message and increments stats_.fatalErrors.
    void RecordFatalError(const std::string& message);

    BootState& State() { return state_; }
    const BootState& State() const { return state_; }
    ConsoleStats& Stats() { return stats_; }
    const ConsoleStats& Stats() const { return stats_; }

    // Counts how many requested BigFile .DPC archives exist on disk in the attached Vfs.
    uint32_t CountExistingBigFiles() const;

    // Case-insensitive lookups over structured level and vehicle definitions parsed from .tsc scripts.
    const LevelDef* FindLevelDef(const char* nameOrShort) const;
    const VehicleDef* FindVehicleDef(const char* meshId) const;

private:
    struct CommandEntry
    {
        std::string name;
        std::string acronym;
        uint32_t fullHash = 0;
        uint32_t aliasHash = 0;
        CommandFn fn = nullptr;
        void* userData = nullptr;
    };

    const CommandEntry* FindCommand(const char* name) const;
    bool IsConditionActive() const;
    void PushCondition(bool cond);
    void ToggleElseCondition();
    void PopCondition();
    bool HandleDirective(const std::vector<CommandArg>& args, bool* handledOut);

    static bool TokenizeCommand(const char* line, std::vector<CommandArg>* outArgs);
    static bool StripComments(std::string* line, int* commentDepth);
    static std::string ExpandScriptArgs(const std::string& line, const std::vector<std::string>& scriptArgs);
    static std::string ToLowerAscii(const std::string& s);
    static bool EqualsIgnoreCase(const std::string& a, const char* b);

    void RegisterBuiltinCommands();

    platform::Vfs* vfs_ = nullptr;
    std::vector<CommandEntry> commands_;
    std::vector<std::string> flags_;
    std::vector<uint8_t> condStack_;
    std::vector<std::string> activeScriptStack_;
    std::string skippedScript_; // normalized like the names on the stack
    BootState state_;
    ConsoleStats stats_;
};

} // namespace console
} // namespace fuelgx
