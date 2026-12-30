// src/tsc_console.cpp
//
// Portable C++17 reimplementation of Zouna's Console_Z (0x0069A590) and ConsoleInterp_Z (0x007C2110 / 0x007C2340).

#include "fuelgx/tsc_console.h"

#include <cstring>

namespace fuelgx
{
namespace console
{

namespace
{

// Exact Zouna CRC32 lookup table from Name_Z::GetID (0x00669160 / data 0x00A01DC8).
constexpr uint32_t kCrc32Table[256] = {
    0x00000000u, 0x04C11DB7u, 0x09823B6Eu, 0x0D4326D9u, 0x130476DCu, 0x17C56B6Bu, 0x1A864DB2u, 0x1E475005u,
    0x2608EDB8u, 0x22C9F00Fu, 0x2F8AD6D6u, 0x2B4BCB61u, 0x350C9B64u, 0x31CD86D3u, 0x3C8EA00Au, 0x384FBDBDu,
    0x4C11DB70u, 0x48D0C6C7u, 0x4593E01Eu, 0x4152FDA9u, 0x5F15ADACu, 0x5BD4B01Bu, 0x569796C2u, 0x52568B75u,
    0x6A1936C8u, 0x6ED82B7Fu, 0x639B0DA6u, 0x675A1011u, 0x791D4014u, 0x7DDC5DA3u, 0x709F7B7Au, 0x745E66CDu,
    0x9823B6E0u, 0x9CE2AB57u, 0x91A18D8Eu, 0x95609039u, 0x8B27C03Cu, 0x8FE6DD8Bu, 0x82A5FB52u, 0x8664E6E5u,
    0xBE2B5B58u, 0xBAEA46EFu, 0xB7A96036u, 0xB3687D81u, 0xAD2F2D84u, 0xA9EE3033u, 0xA4AD16EAu, 0xA06C0B5Du,
    0xD4326D90u, 0xD0F37027u, 0xDDB056FEu, 0xD9714B49u, 0xC7361B4Cu, 0xC3F706FBu, 0xCEB42022u, 0xCA753D95u,
    0xF23A8028u, 0xF6FB9D9Fu, 0xFBB8BB46u, 0xFF79A6F1u, 0xE13EF6F4u, 0xE5FFEB43u, 0xE8BCCD9Au, 0xEC7DD02Du,
    0x34867077u, 0x30476DC0u, 0x3D044B19u, 0x39C556AEu, 0x278206ABu, 0x23431B1Cu, 0x2E003DC5u, 0x2AC12072u,
    0x128E9DCFu, 0x164F8078u, 0x1B0CA6A1u, 0x1FCDBB16u, 0x018AEB13u, 0x054BF6A4u, 0x0808D07Du, 0x0CC9CDCAu,
    0x7897AB07u, 0x7C56B6B0u, 0x71159069u, 0x75D48DDEu, 0x6B93DDDBu, 0x6F52C06Cu, 0x6211E6B5u, 0x66D0FB02u,
    0x5E9F46BFu, 0x5A5E5B08u, 0x571D7DD1u, 0x53DC6066u, 0x4D9B3063u, 0x495A2DD4u, 0x44190B0Du, 0x40D816BAu,
    0xACA5C697u, 0xA864DB20u, 0xA527FDF9u, 0xA1E6E04Eu, 0xBFA1B04Bu, 0xBB60ADFCu, 0xB6238B25u, 0xB2E29692u,
    0x8AAD2B2Fu, 0x8E6C3698u, 0x832F1041u, 0x87EE0DF6u, 0x99A95DF3u, 0x9D684044u, 0x902B669Du, 0x94EA7B2Au,
    0xE0B41DE7u, 0xE4750050u, 0xE9362689u, 0xEDF73B3Eu, 0xF3B06B3Bu, 0xF771768Cu, 0xFA325055u, 0xFEF34DE2u,
    0xC6BCF05Fu, 0xC27DEDE8u, 0xCF3ECB31u, 0xCBFFD686u, 0xD5B88683u, 0xD1799B34u, 0xDC3ABDEDu, 0xD8FBA05Au,
    0x690CE0EEu, 0x6DCDFD59u, 0x608EDB80u, 0x644FC637u, 0x7A089632u, 0x7EC98B85u, 0x738AAD5Cu, 0x774BB0EBu,
    0x4F040D56u, 0x4BC510E1u, 0x46863638u, 0x42472B8Fu, 0x5C007B8Au, 0x58C1663Du, 0x558240E4u, 0x51435D53u,
    0x251D3B9Eu, 0x21DC2629u, 0x2C9F00F0u, 0x285E1D47u, 0x36194D42u, 0x32D850F5u, 0x3F9B762Cu, 0x3B5A6B9Bu,
    0x0315D626u, 0x07D4CB91u, 0x0A97ED48u, 0x0E56F0FFu, 0x1011A0FAu, 0x14D0BD4Du, 0x19939B94u, 0x1D528623u,
    0xF12F560Eu, 0xF5EE4BB9u, 0xF8AD6D60u, 0xFC6C70D7u, 0xE22B20D2u, 0xE6EA3D65u, 0xEBA91BBCu, 0xEF68060Bu,
    0xD727BBB6u, 0xD3E6A601u, 0xDEA580D8u, 0xDA649D6Fu, 0xC423CD6Au, 0xC0E2D0DDu, 0xCDA1F604u, 0xC960EBB3u,
    0xBD3E8D7Eu, 0xB9FF90C9u, 0xB4BCB610u, 0xB07DABA7u, 0xAE3AFBA2u, 0xAAFBE615u, 0xA7B8C0CCu, 0xA379DD7Bu,
    0x9B3660C6u, 0x9FF77D71u, 0x92B45BA8u, 0x9675461Fu, 0x8832161Au, 0x8CF30BADu, 0x81B02D74u, 0x857130C3u,
    0x5D8A9099u, 0x594B8D2Eu, 0x5408ABF7u, 0x50C9B640u, 0x4E8EE645u, 0x4A4FFBF2u, 0x470CDD2Bu, 0x43CDC09Cu,
    0x7B827D21u, 0x7F436096u, 0x7200464Fu, 0x76C15BF8u, 0x68860BFDu, 0x6C47164Au, 0x61043093u, 0x65C52D24u,
    0x119B4BE9u, 0x155A565Eu, 0x18197087u, 0x1CD86D30u, 0x029F3D35u, 0x065E2082u, 0x0B1D065Bu, 0x0FDC1BECu,
    0x3793A651u, 0x3352BBE6u, 0x3E119D3Fu, 0x3AD08088u, 0x2497D08Du, 0x2056CD3Au, 0x2D15EBE3u, 0x29D4F654u,
    0xC5A92679u, 0xC1683BCEu, 0xCC2B1D17u, 0xC8EA00A0u, 0xD6AD50A5u, 0xD26C4D12u, 0xDF2F6BCBu, 0xDBEE767Cu,
    0xE3A1CBC1u, 0xE760D676u, 0xEA23F0AFu, 0xEEE2ED18u, 0xF0A5BD1Du, 0xF464A0AAu, 0xF9278673u, 0xFDE69BC4u,
    0x89B8FD09u, 0x8D79E0BEu, 0x803AC667u, 0x84FBDBD0u, 0x9ABC8BD5u, 0x9E7D9662u, 0x933EB0BBu, 0x97FFAD0Cu,
    0xAFB010B1u, 0xAB710D06u, 0xA6322BDFu, 0xA2F33668u, 0xBCB4666Du, 0xB8757BDAu, 0xB5365D03u, 0xB1F740B4u,
};

uint8_t FoldLowerAscii(uint8_t c)
{
    if (c >= 'A' && c <= 'Z')
        return static_cast<uint8_t>(c - 'A' + 'a');
    return c;
}

bool HasSuffixIgnoreCase(const std::string& s, const char* suffix)
{
    const size_t slen = std::strlen(suffix);
    if (s.size() < slen)
        return false;
    const size_t off = s.size() - slen;
    for (size_t i = 0; i < slen; ++i)
    {
        if (FoldLowerAscii(static_cast<uint8_t>(s[off + i])) != FoldLowerAscii(static_cast<uint8_t>(suffix[i])))
            return false;
    }
    return true;
}

bool EqualsIgnoreCaseAscii(const std::string& a, const char* b)
{
    if (!b)
        return false;
    size_t i = 0;
    for (; i < a.size() && b[i]; ++i)
    {
        if (FoldLowerAscii(static_cast<uint8_t>(a[i])) != FoldLowerAscii(static_cast<uint8_t>(b[i])))
            return false;
    }
    return i == a.size() && b[i] == '\0';
}

LevelDef* FindMutableLevelDef(BootState& state, const char* nameOrShort)
{
    if (!nameOrShort || !nameOrShort[0])
        return nullptr;
    for (LevelDef& def : state.levelDefs)
    {
        if (EqualsIgnoreCaseAscii(def.name, nameOrShort) || EqualsIgnoreCaseAscii(def.shortName, nameOrShort))
            return &def;
    }
    return nullptr;
}

VehicleDef* FindOrCreateVehicleDef(BootState& state, const std::string& meshId)
{
    for (VehicleDef& def : state.vehicleDefs)
    {
        if (EqualsIgnoreCaseAscii(def.meshId, meshId.c_str()))
            return &def;
    }
    VehicleDef def;
    def.meshId = meshId;
    state.vehicleDefs.push_back(std::move(def));
    return &state.vehicleDefs.back();
}

// ---- Built-in Zouna engine command handlers ------------------------------------------------------------------------

bool CmdSource(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() < 2)
    {
        c.RecordFatalError("BSource/Source requires a script path argument");
        return false;
    }
    std::vector<std::string> scriptArgs;
    for (size_t i = 2; i < args.size(); ++i)
        scriptArgs.push_back(args[i].text);
    return c.ExecuteScript(args[1].text.c_str(), scriptArgs);
}

bool CmdNoopOk(Console&, const std::vector<CommandArg>&, void*)
{
    return true;
}

bool CmdEnableBF(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() < 2)
        return false;
    c.State().bfMode = args[1].text;
    return true;
}

bool CmdSetBFPath(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().bfPath = args[1].text;
    return true;
}

bool CmdSetDBPath(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().dbPath = args[1].text;
    return true;
}

bool CmdSetDFPath(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().dfPath = args[1].text;
    return true;
}

bool HandleOpenBigFile(Console& c, const std::vector<CommandArg>& args, bool streamed)
{
    if (args.size() < 2)
        return false;
    BigFileRecord rec;
    rec.logicalName = args[1].text;
    std::string norm = platform::Vfs::NormalizeVirtualPath(rec.logicalName.c_str());
    if (!HasSuffixIgnoreCase(norm, ".dpc"))
        norm += ".DPC";
    rec.dpcPath = norm;
    rec.streamed = streamed;
    rec.existsInVfs = (c.GetVfs() != nullptr) && c.GetVfs()->FileExists(rec.dpcPath.c_str());
    rec.closed = false;
    c.State().activeBigFile = rec.dpcPath;
    c.State().bigFiles.push_back(std::move(rec));
    return true;
}

bool CmdOpenBF(Console& c, const std::vector<CommandArg>& args, void*)
{
    return HandleOpenBigFile(c, args, false);
}

bool CmdOpenBFS(Console& c, const std::vector<CommandArg>& args, void*)
{
    return HandleOpenBigFile(c, args, true);
}

bool CmdCloseBF(Console& c, const std::vector<CommandArg>&, void*)
{
    if (!c.State().bigFiles.empty())
        c.State().bigFiles.back().closed = true;
    c.State().activeBigFile.clear();
    return true;
}

bool CmdLoadFont(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().fonts.push_back(args[1].text);
    return true;
}

bool CmdLoadObjectLib(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().objectLibs.push_back(args[1].text);
    return true;
}

bool CmdLoadMaterialLib(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().materialLibs.push_back(args[1].text);
    return true;
}

bool CmdAddMaterialLib(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() < 2)
        return true;

    const std::string& levelName = args[1].text;
    const std::string& dpcName = (args.size() >= 3) ? args[2].text : args[1].text;
    c.State().materialLibs.push_back(dpcName);

    LevelDef* def = FindMutableLevelDef(c.State(), levelName.c_str());
    if (def)
    {
        if (args.size() >= 3)
            def->loadingDpc = args[2].text;
        if (args.size() >= 4)
            def->loadingPath = args[3].text;
    }
    return true;
}

bool CmdLoadSysRtc(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().sysRtcs.push_back(args[1].text);
    return true;
}

bool CmdSetGameTSCFolder(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().gameTscFolder = args[1].text;
    if (args.size() >= 3)
        c.State().gameTscProfile = args[2].text;
    return true;
}

bool CmdAddJoyStick(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2 && args[1].isNumeric)
        c.State().joysticks.push_back(static_cast<int>(args[1].floatVal));
    return true;
}

bool CmdSetJob(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().job = args[1].text;
    return true;
}

bool CmdAddLangDefine(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().languages.push_back(args[1].text);
    return true;
}

bool CmdSetLanguage(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().language = args[1].text;
    return true;
}

bool CmdSetLanguageAuto(Console& c, const std::vector<CommandArg>&, void*)
{
    if (c.State().language.empty())
        c.State().language = "ENGLISH";
    return true;
}

bool CmdSetLoadingStep(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2 && args[1].isNumeric)
        c.State().loadingStep = args[1].floatVal;
    return true;
}

bool CmdInitRandomSeed(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2 && args[1].isNumeric)
        c.State().randomSeed = static_cast<uint32_t>(args[1].floatVal);
    return true;
}

bool CmdStartNetwork(Console& c, const std::vector<CommandArg>&, void*)
{
    c.State().networkStarted = true;
    return true;
}

bool CmdStartLoadingLevel(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 3)
        c.State().loadingLevel = args[2].text;
    else if (args.size() >= 2)
        c.State().loadingLevel = args[1].text;
    return true;
}

bool CmdPlayLevel(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().playLevel = args[1].text;
    return true;
}

bool HandleAddLevel(Console& c, const std::vector<CommandArg>& args, bool streamed)
{
    if (args.size() < 2)
        return true;

    c.State().levels.push_back(args[1].text);

    LevelDef def;
    def.name = args[1].text;
    def.shortName = (args.size() >= 3) ? args[2].text : args[1].text;
    def.inMaster = (args.size() >= 4 && args[3].isNumeric) ? (args[3].floatVal != 0.0f) : false;
    def.streamed = streamed;
    def.descriptionId = (args.size() >= 5 && args[4].isNumeric) ? static_cast<int>(args[4].floatVal) : 0;
    c.State().levelDefs.push_back(std::move(def));
    return true;
}

bool CmdAddLevel(Console& c, const std::vector<CommandArg>& args, void*)
{
    return HandleAddLevel(c, args, false);
}

bool CmdAddStreamLevel(Console& c, const std::vector<CommandArg>& args, void*)
{
    return HandleAddLevel(c, args, true);
}

bool CmdAddCharacter(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().characters.push_back(args[1].text);
    return true;
}

bool CmdAddVehicleInfo(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() < 2)
        return true;
    VehicleDef* v = FindOrCreateVehicleDef(c.State(), args[1].text);
    if (args.size() >= 3)
        v->category = args[2].text;
    if (args.size() >= 4)
        v->roadType = args[3].text;
    if (args.size() >= 5 && args[4].isNumeric)
        v->variant = static_cast<int>(args[4].floatVal);
    if (args.size() >= 6)
        v->locKey = args[5].text;
    if (args.size() >= 7 && args[6].isNumeric)
        v->price = static_cast<int>(args[6].floatVal);
    if (args.size() >= 8 && args[7].isNumeric)
        v->unlockTier = static_cast<int>(args[7].floatVal);
    if (args.size() >= 9)
        v->vehicleClass = args[8].text;
    return true;
}

bool CmdAddVehicleParams(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() < 2)
        return true;
    VehicleDef* v = FindOrCreateVehicleDef(c.State(), args[1].text);
    if (args.size() >= 3)
        v->dynName = args[2].text;
    if (args.size() >= 4)
        v->skelName = args[3].text;
    if (args.size() >= 5)
        v->pilotSkin = args[4].text;
    return true;
}

bool CmdAddVehicleGPS(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() < 2)
        return true;
    VehicleDef* v = FindOrCreateVehicleDef(c.State(), args[1].text);
    if (args.size() >= 3)
        v->gpsType = args[2].text;
    return true;
}

bool CmdAddVehicleUnlock(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() < 2)
        return true;
    VehicleDef* v = FindOrCreateVehicleDef(c.State(), args[1].text);
    if (args.size() >= 3 && args[2].isNumeric && v->price == 0)
        v->price = static_cast<int>(args[2].floatVal);
    return true;
}

bool CmdAddVehicleInterfaceParams(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() < 2)
        return true;
    (void)FindOrCreateVehicleDef(c.State(), args[1].text);
    return true;
}

bool CmdAddVehicleColor(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() < 2)
        return true;
    VehicleDef* v = FindOrCreateVehicleDef(c.State(), args[1].text);
    if (args.size() >= 3)
        v->colors.push_back(args[2].text);
    return true;
}

bool CmdAddLevelMenu(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2)
        c.State().levelMenus.push_back(args[1].text);
    return true;
}

bool CmdInitGameMgr(Console& c, const std::vector<CommandArg>&, void*)
{
    c.State().gameMgrInitialized = true;
    return true;
}

bool CmdInitEmptySave(Console& c, const std::vector<CommandArg>&, void*)
{
    c.State().emptySaveInitialized = true;
    return true;
}

bool CmdDisableConsole(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2 && args[1].isNumeric)
        c.State().consoleDisabled = (args[1].floatVal != 0.0f);
    else
        c.State().consoleDisabled = true;
    return true;
}

bool CmdPlayMovie(Console&, const std::vector<CommandArg>& args, void*)
{
    const char* path = (args.size() >= 2) ? args[1].text.c_str() : "";
    return platform::stubs::BinkPlayMovie(path);
}

bool CmdDisableMovie(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2 && args[1].isNumeric)
        c.State().moviesDisabled = (args[1].floatVal != 0.0f);
    else
        c.State().moviesDisabled = true;
    return true;
}

bool CmdEnableVsync(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2 && args[1].isNumeric)
        c.State().vsyncEnabled = (args[1].floatVal != 0.0f);
    else
        c.State().vsyncEnabled = true;
    return true;
}

bool CmdEnableBloom(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2 && args[1].isNumeric)
        c.State().bloomEnabled = (args[1].floatVal != 0.0f);
    else
        c.State().bloomEnabled = true;
    return true;
}

bool CmdSetTimeFactor(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 2 && args[1].isNumeric)
        c.State().timeFactor = args[1].floatVal;
    return true;
}

bool CmdPutParameter(Console& c, const std::vector<CommandArg>& args, void*)
{
    if (args.size() >= 3)
        c.State().parameters[args[1].text] = args[2].text;
    else if (args.size() >= 2)
        c.State().parameters[args[1].text] = "1";
    return true;
}

bool CmdExit(Console& c, const std::vector<CommandArg>&, void*)
{
    c.State().exitRequested = true;
    return true;
}

bool CmdPause(Console& c, const std::vector<CommandArg>&, void*)
{
    c.State().paused = true;
    return true;
}

bool CmdUnPause(Console& c, const std::vector<CommandArg>&, void*)
{
    c.State().paused = false;
    return true;
}

} // namespace

// ---- Free helpers --------------------------------------------------------------------------------------------------
uint32_t HashCommandName(const char* name)
{
    if (!name)
        return 0;
    uint32_t crc = 0;
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(name); *p; ++p)
    {
        const uint8_t low = FoldLowerAscii(*p);
        crc = (crc >> 8) ^ kCrc32Table[(low ^ crc) & 0xFFu];
    }
    return crc;
}

std::string ExtractCommandAcronym(const char* name)
{
    std::string out;
    if (!name)
        return out;
    for (const char* p = name; *p && out.size() < 15; ++p)
    {
        if ((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9'))
            out.push_back(*p);
    }
    return out;
}

bool ParseZounaFloat(const char* token, float* outVal)
{
    if (!token || !token[0])
        return false;

    size_t i = 0;
    bool negative = false;
    if (token[0] == '-')
    {
        negative = true;
        i = 1;
        if (!token[i])
            return false;
    }

    float val = 0.0f;
    float fracScale = 0.1f;
    bool hasDot = false;
    bool hasDigit = false;

    for (; token[i]; ++i)
    {
        const char ch = token[i];
        if (ch >= '0' && ch <= '9')
        {
            hasDigit = true;
            const int d = ch - '0';
            if (hasDot)
            {
                val += static_cast<float>(d) * fracScale;
                fracScale *= 0.1f;
            }
            else
            {
                val = val * 10.0f + static_cast<float>(d);
            }
        }
        else if (ch == '.')
        {
            if (hasDot)
                return false;
            hasDot = true;
        }
        else if (ch == 'f' && token[i + 1] == '\0')
        {
            if (!hasDot || !hasDigit)
                return false;
            break;
        }
        else
        {
            return false;
        }
    }

    if (!hasDigit)
        return false;
    if (negative)
        val = -val;
    if (outVal)
        *outVal = val;
    return true;
}

// ---- Console -------------------------------------------------------------------------------------------------------
Console::Console(platform::Vfs* vfs) : vfs_(vfs) {}

void Console::InitializeDefaults()
{
    commands_.clear();
    flags_.clear();
    ResetSession();
    RegisterBuiltinCommands();

    // Default platform / build defines matching Console_Z::Init (0x0068ED90) and WinMain init (0x0081CDB0).
    SetFlag("_MASTER");
    SetFlag("_BIGFILE");
    SetFlag("_PC");
}

void Console::ResetSession()
{
    condStack_.clear();
    activeScriptStack_.clear();
    state_ = BootState{};
    stats_ = ConsoleStats{};
}

std::string Console::ToLowerAscii(const std::string& s)
{
    std::string out = s;
    for (char& c : out)
        c = static_cast<char>(FoldLowerAscii(static_cast<uint8_t>(c)));
    return out;
}

bool Console::EqualsIgnoreCase(const std::string& a, const char* b)
{
    if (!b)
        return false;
    size_t i = 0;
    for (; i < a.size() && b[i]; ++i)
    {
        if (FoldLowerAscii(static_cast<uint8_t>(a[i])) != FoldLowerAscii(static_cast<uint8_t>(b[i])))
            return false;
    }
    return i == a.size() && b[i] == '\0';
}

void Console::RegisterCommand(const char* name, CommandFn fn, void* userData)
{
    if (!name || !name[0] || !fn)
        return;

    const uint32_t fullHash = HashCommandName(name);
    const std::string acronym = ExtractCommandAcronym(name);
    const uint32_t aliasHash = acronym.empty() ? 0u : HashCommandName(acronym.c_str());

    for (CommandEntry& e : commands_)
    {
        if (e.fullHash == fullHash)
        {
            e.name = name;
            e.acronym = acronym;
            e.aliasHash = aliasHash;
            e.fn = fn;
            e.userData = userData;
            return;
        }
    }

    CommandEntry entry;
    entry.name = name;
    entry.acronym = acronym;
    entry.fullHash = fullHash;
    entry.aliasHash = aliasHash;
    entry.fn = fn;
    entry.userData = userData;
    commands_.push_back(std::move(entry));
}

const Console::CommandEntry* Console::FindCommand(const char* name) const
{
    if (!name || !name[0])
        return nullptr;
    const uint32_t hash = HashCommandName(name);
    // Exact full-name hash match first.
    for (const CommandEntry& e : commands_)
    {
        if (e.fullHash == hash)
            return &e;
    }
    // Fallback to uppercase+digit acronym alias (0x0069A4F0).
    for (const CommandEntry& e : commands_)
    {
        if (e.aliasHash != 0 && e.aliasHash == hash)
            return &e;
    }
    return nullptr;
}

void Console::SetFlag(const char* symbol)
{
    if (!symbol || !symbol[0])
        return;
    if (!IsConditionActive())
        return;
    if (HasFlag(symbol))
        return;
    flags_.emplace_back(symbol);
}

void Console::UnsetFlag(const char* symbol)
{
    if (!symbol || !symbol[0])
        return;
    if (!IsConditionActive())
        return;
    for (size_t i = 0; i < flags_.size(); ++i)
    {
        if (EqualsIgnoreCase(flags_[i], symbol))
        {
            flags_.erase(flags_.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
    }
}

bool Console::HasFlag(const char* symbol) const
{
    if (!symbol || !symbol[0])
        return false;
    for (const std::string& f : flags_)
    {
        if (EqualsIgnoreCase(f, symbol))
            return true;
    }
    return false;
}

bool Console::IsConditionActive() const
{
    return condStack_.empty() || condStack_.back() != 0;
}

void Console::PushCondition(bool cond)
{
    // Matches 0x0069AE60: if outer branch is false, inner branch is forced false.
    const bool parentActive = IsConditionActive();
    condStack_.push_back((parentActive && cond) ? 1u : 0u);
}

void Console::ToggleElseCondition()
{
    // Matches 0x0069AE90: flip top only when parent branch (depth - 2) is active or depth == 1.
    if (condStack_.empty())
        return;
    if (condStack_.size() >= 2 && condStack_[condStack_.size() - 2] == 0)
        return;
    condStack_.back() = (condStack_.back() == 0) ? 1u : 0u;
}

void Console::PopCondition()
{
    if (!condStack_.empty())
        condStack_.pop_back();
}

bool Console::TokenizeCommand(const char* line, std::vector<CommandArg>* outArgs)
{
    outArgs->clear();
    if (!line)
        return false;

    size_t i = 0;
    while (line[i] == ' ' || line[i] == '\t')
        ++i;

    while (line[i] != '\0' && outArgs->size() < kMaxCommandArgs)
    {
        std::string tok;
        while (line[i] != '\0' && line[i] != ' ' && line[i] != '\t')
        {
            if (line[i] == '\\' && line[i + 1] == '"')
            {
                tok.push_back('"');
                i += 2;
            }
            else if (line[i] == '"')
            {
                ++i; // opening quote
                while (line[i] != '\0' && line[i] != '"')
                {
                    if (line[i] == '\\' && line[i + 1] == '"')
                    {
                        tok.push_back('"');
                        i += 2;
                    }
                    else
                    {
                        tok.push_back(line[i]);
                        ++i;
                    }
                }
                if (line[i] == '"')
                    ++i; // closing quote
            }
            else
            {
                tok.push_back(line[i]);
                ++i;
            }
        }

        CommandArg arg;
        arg.text = std::move(tok);
        float f = 0.0f;
        if (!arg.text.empty() && ParseZounaFloat(arg.text.c_str(), &f))
        {
            arg.isNumeric = true;
            arg.floatVal = f;
        }
        else if (EqualsIgnoreCase(arg.text, "TRUE") || EqualsIgnoreCase(arg.text, "On"))
        {
            arg.isNumeric = true;
            arg.floatVal = 1.0f;
        }
        else if (EqualsIgnoreCase(arg.text, "FALSE") || EqualsIgnoreCase(arg.text, "Off"))
        {
            arg.isNumeric = true;
            arg.floatVal = 0.0f;
        }

        outArgs->push_back(std::move(arg));

        while (line[i] == ' ' || line[i] == '\t')
            ++i;
    }

    return !outArgs->empty();
}

bool Console::HandleDirective(const std::vector<CommandArg>& args, bool* handledOut)
{
    *handledOut = false;
    if (args.empty() || args[0].text.empty() || args[0].text[0] != '#')
        return false;

    const std::string& dir = args[0].text;
    const size_t argc = args.size();

    if (EqualsIgnoreCase(dir, "#ENDIF") && argc == 1)
    {
        PopCondition();
        ++stats_.directivesExecuted;
        *handledOut = true;
        return true;
    }
    if (EqualsIgnoreCase(dir, "#ELSE") && argc == 1)
    {
        ToggleElseCondition();
        ++stats_.directivesExecuted;
        *handledOut = true;
        return true;
    }
    if (EqualsIgnoreCase(dir, "#SET") && argc == 2)
    {
        SetFlag(args[1].text.c_str());
        ++stats_.directivesExecuted;
        *handledOut = true;
        return true;
    }
    if (EqualsIgnoreCase(dir, "#UNSET") && argc == 2)
    {
        UnsetFlag(args[1].text.c_str());
        ++stats_.directivesExecuted;
        *handledOut = true;
        return true;
    }
    if ((EqualsIgnoreCase(dir, "#IFDEF") || EqualsIgnoreCase(dir, "#IF")) && argc == 2)
    {
        PushCondition(HasFlag(args[1].text.c_str()));
        ++stats_.directivesExecuted;
        *handledOut = true;
        return true;
    }
    if ((EqualsIgnoreCase(dir, "#IFNDEF") || EqualsIgnoreCase(dir, "#IFNOT")) && argc == 2)
    {
        PushCondition(!HasFlag(args[1].text.c_str()));
        ++stats_.directivesExecuted;
        *handledOut = true;
        return true;
    }
    if (EqualsIgnoreCase(dir, "#IF") && argc > 3)
    {
        // Matches 0x0069A872..0x0069A90D: even argc, left-to-right || and && over symbol flags.
        if ((argc & 1u) != 0u)
        {
            RecordFatalError("Malformed #IF expression (odd token count)");
            *handledOut = true;
            return false;
        }
        bool acc = HasFlag(args[1].text.c_str());
        for (size_t idx = 2; idx + 1 < argc; idx += 2)
        {
            const std::string& op = args[idx].text;
            const bool rhs = HasFlag(args[idx + 1].text.c_str());
            if (op == "||")
            {
                acc = acc || rhs;
            }
            else if (op == "&&")
            {
                acc = acc && rhs;
            }
            else
            {
                RecordFatalError(std::string("Malformed #IF operator: ") + op);
                *handledOut = true;
                return false;
            }
        }
        PushCondition(acc);
        ++stats_.directivesExecuted;
        *handledOut = true;
        return true;
    }
    if (EqualsIgnoreCase(dir, "#define") && argc == 3)
    {
        if (IsConditionActive())
        {
            state_.defines[args[1].text] = args[2].text;
            // Also check if arg[1] names a registered command (matching 0x0069A922 shift-left dispatch).
            const CommandEntry* shifted = FindCommand(args[1].text.c_str());
            if (shifted)
            {
                std::vector<CommandArg> shiftedArgs(args.begin() + 1, args.end());
                ++stats_.commandsExecuted;
                ++stats_.knownCommandsExecuted;
                *handledOut = true;
                return shifted->fn(*this, shiftedArgs, shifted->userData);
            }
        }
        ++stats_.directivesExecuted;
        *handledOut = true;
        return true;
    }

    return false;
}

bool Console::ExecuteCommand(const char* commandLine)
{
    std::vector<CommandArg> args;
    if (!TokenizeCommand(commandLine, &args))
        return true;

    const CommandEntry* cmd = FindCommand(args[0].text.c_str());
    if (!cmd && !args[0].text.empty() && args[0].text[0] == '#')
    {
        bool handled = false;
        const bool ok = HandleDirective(args, &handled);
        if (handled)
            return ok;
    }

    if (!IsConditionActive())
    {
        ++stats_.skippedInactiveCommands;
        return true;
    }

    ++stats_.commandsExecuted;
    if (!cmd)
    {
        ++stats_.unknownCommandExecutions;
        ++stats_.unknownCommands[ToLowerAscii(args[0].text)];
        return false;
    }

    ++stats_.knownCommandsExecuted;
    return cmd->fn(*this, args, cmd->userData);
}

bool Console::ExecuteCommandLine(const char* line)
{
    if (!line || !line[0])
        return true;

    // Matches 0x0069AB70: split on ';' outside of unescaped double quotes.
    bool overallOk = true;
    bool inQuotes = false;
    std::string segment;

    for (size_t i = 0; line[i] != '\0'; ++i)
    {
        const char ch = line[i];
        if (ch == '"' && (i == 0 || line[i - 1] != '\\'))
            inQuotes = !inQuotes;

        if (!inQuotes && ch == ';')
        {
            if (!segment.empty())
            {
                if (!ExecuteCommand(segment.c_str()))
                    overallOk = false;
                segment.clear();
            }
        }
        else
        {
            segment.push_back(ch);
        }
    }

    if (!segment.empty())
    {
        if (!ExecuteCommand(segment.c_str()))
            overallOk = false;
    }
    return overallOk;
}

bool Console::StripComments(std::string* line, int* commentDepth)
{
    // Matches ConsoleInterp_Z line processor (0x007C2340): nested /* */ block comments + // line comments.
    if (!line || !commentDepth)
        return false;

    for (;;)
    {
        const size_t openPos = line->find("/*");
        const size_t closePos = line->find("*/");

        if (openPos == std::string::npos && closePos == std::string::npos)
            break;

        if (openPos != std::string::npos && (closePos == std::string::npos || openPos < closePos))
        {
            if (closePos != std::string::npos && *commentDepth == 0)
            {
                line->erase(openPos, (closePos + 2) - openPos);
                continue;
            }
            if (*commentDepth > 0)
                line->clear();
            else
                line->erase(openPos);
            ++(*commentDepth);
            break;
        }
        else
        {
            // closePos != npos and (openPos == npos || closePos < openPos)
            if (*commentDepth > 0)
            {
                line->erase(0, closePos + 2);
                --(*commentDepth);
            }
            else
            {
                // Unmatched closing */ outside block comment: strip up through */ safely.
                line->erase(0, closePos + 2);
            }
        }
    }

    if (*commentDepth > 0)
    {
        line->clear();
        return false;
    }

    // Strip // line comments outside of double quotes.
    bool inQuotes = false;
    for (size_t i = 0; i + 1 < line->size(); ++i)
    {
        if ((*line)[i] == '"' && (i == 0 || (*line)[i - 1] != '\\'))
            inQuotes = !inQuotes;
        if (!inQuotes && (*line)[i] == '/' && (*line)[i + 1] == '/')
        {
            line->erase(i);
            break;
        }
    }

    // Trim trailing CR/LF/spaces/tabs.
    while (!line->empty() &&
           (line->back() == '\r' || line->back() == '\n' || line->back() == ' ' || line->back() == '\t'))
    {
        line->pop_back();
    }

    // Check if anything non-whitespace remains.
    for (char c : *line)
    {
        if (c != ' ' && c != '\t')
            return true;
    }
    line->clear();
    return false;
}

std::string Console::ExpandScriptArgs(const std::string& line, const std::vector<std::string>& scriptArgs)
{
    if (scriptArgs.empty() || line.find('%') == std::string::npos)
        return line;

    std::string out;
    out.reserve(line.size() + 16);
    for (size_t i = 0; i < line.size(); ++i)
    {
        if (line[i] == '%' && i + 1 < line.size() && line[i + 1] >= '1' && line[i + 1] <= '9')
        {
            const size_t argIdx = static_cast<size_t>(line[i + 1] - '1');
            if (argIdx < scriptArgs.size())
            {
                out += scriptArgs[argIdx];
                ++i;
                continue;
            }
        }
        out.push_back(line[i]);
    }
    return out;
}

void Console::SkipScript(const char* virtualPath)
{
    skippedScript_ = ToLowerAscii(platform::Vfs::NormalizeVirtualPath(virtualPath));
}

bool Console::ExecuteScript(const char* virtualPath, const std::vector<std::string>& scriptArgs)
{
    if (!virtualPath || !virtualPath[0])
    {
        RecordFatalError("Empty script path");
        return false;
    }
    if (!vfs_)
    {
        RecordFatalError(std::string("No VFS attached while sourcing: ") + virtualPath);
        return false;
    }

    const std::string normKey = ToLowerAscii(platform::Vfs::NormalizeVirtualPath(virtualPath));
    for (const std::string& active : activeScriptStack_)
    {
        if (active == normKey)
        {
            RecordFatalError(std::string("Recursive script cycle detected: ") + virtualPath);
            return false;
        }
    }
    if (activeScriptStack_.size() >= kMaxScriptDepth)
    {
        RecordFatalError(std::string("Max script recursion depth exceeded at: ") + virtualPath);
        return false;
    }

    if (normKey == skippedScript_ && vfs_->FileExists(virtualPath))
        return true;

    std::string content;
    if (!vfs_->ReadFileText(virtualPath, &content))
    {
        RecordFatalError(std::string("Failed to open script: ") + virtualPath);
        return false;
    }

    return ExecuteScriptBuffer(virtualPath, content, scriptArgs);
}

bool Console::ExecuteScriptBuffer(const char* virtualName, const std::string& content,
                                  const std::vector<std::string>& scriptArgs)
{
    const std::string displayName = (virtualName && virtualName[0]) ? virtualName : "<memory>";
    const std::string normKey = ToLowerAscii(platform::Vfs::NormalizeVirtualPath(displayName.c_str()));

    for (const std::string& active : activeScriptStack_)
    {
        if (active == normKey)
        {
            RecordFatalError(std::string("Recursive script cycle detected: ") + displayName);
            return false;
        }
    }
    if (activeScriptStack_.size() >= kMaxScriptDepth)
    {
        RecordFatalError(std::string("Max script recursion depth exceeded at: ") + displayName);
        return false;
    }

    activeScriptStack_.push_back(normKey);
    const uint32_t depth = static_cast<uint32_t>(activeScriptStack_.size());
    if (depth > stats_.maxScriptDepthReached)
        stats_.maxScriptDepthReached = depth;

    ++stats_.scriptsExecuted;
    stats_.scriptOrder.push_back(displayName);

    int commentDepth = 0;
    std::string logicalLine;
    size_t pos = 0;
    const size_t n = content.size();

    while (pos <= n)
    {
        size_t nl = content.find('\n', pos);
        if (nl == std::string::npos)
            nl = n;

        std::string rawLine = content.substr(pos, nl - pos);
        if (!rawLine.empty() && rawLine.back() == '\r')
            rawLine.pop_back();

        ++stats_.linesProcessed;

        // Handle trailing backslash line continuation (only when not inside a // comment).
        if (!rawLine.empty() && rawLine.back() == '\\' && rawLine.find("//") == std::string::npos)
        {
            rawLine.pop_back();
            logicalLine += rawLine;
            logicalLine.push_back(' ');
            if (nl == n)
                break;
            pos = nl + 1;
            continue;
        }

        logicalLine += rawLine;
        if (StripComments(&logicalLine, &commentDepth))
        {
            const std::string expanded = ExpandScriptArgs(logicalLine, scriptArgs);
            ExecuteCommandLine(expanded.c_str());
        }
        logicalLine.clear();

        if (nl == n)
            break;
        pos = nl + 1;
    }

    if (!logicalLine.empty() && StripComments(&logicalLine, &commentDepth))
    {
        const std::string expanded = ExpandScriptArgs(logicalLine, scriptArgs);
        ExecuteCommandLine(expanded.c_str());
    }

    activeScriptStack_.pop_back();
    return true;
}

void Console::RecordFatalError(const std::string& message)
{
    ++stats_.fatalErrors;
    stats_.errorMessages.push_back(message);
}

uint32_t Console::CountExistingBigFiles() const
{
    uint32_t count = 0;
    for (const BigFileRecord& bf : state_.bigFiles)
    {
        if (bf.existsInVfs)
            ++count;
    }
    return count;
}

const LevelDef* Console::FindLevelDef(const char* nameOrShort) const
{
    if (!nameOrShort || !nameOrShort[0])
        return nullptr;
    for (const LevelDef& def : state_.levelDefs)
    {
        if (EqualsIgnoreCase(def.name, nameOrShort) || EqualsIgnoreCase(def.shortName, nameOrShort))
            return &def;
    }
    return nullptr;
}

const VehicleDef* Console::FindVehicleDef(const char* meshId) const
{
    if (!meshId || !meshId[0])
        return nullptr;
    for (const VehicleDef& def : state_.vehicleDefs)
    {
        if (EqualsIgnoreCase(def.meshId, meshId))
            return &def;
    }
    return nullptr;
}

void Console::RegisterBuiltinCommands()
{
    // Core Console_Z commands (0x0068A9C0).
    RegisterCommand("BSouRCe", CmdSource);
    RegisterCommand("SouRCe", CmdSource);
    RegisterCommand("eXit", CmdExit);
    RegisterCommand("Pause", CmdPause);
    RegisterCommand("UnPause", CmdUnPause);
    RegisterCommand("Help", CmdNoopOk);
    RegisterCommand("SetFrame", CmdNoopOk);
    RegisterCommand("SetBlockFrame", CmdNoopOk);
    RegisterCommand("SetTimeFactor", CmdSetTimeFactor);
    RegisterCommand("InitRandomSeed", CmdInitRandomSeed);
    RegisterCommand("PrintFreeMem", CmdNoopOk);
    RegisterCommand("CheckHandles", CmdNoopOk);
    RegisterCommand("AsynchCheckHandles", CmdNoopOk);
    RegisterCommand("MemoryGraphColor", CmdNoopOk);
    RegisterCommand("GetMatrixUsage", CmdNoopOk);

    // BigFile & path commands (0x00633450 & 0x0068A9C0 + friendly aliases).
    RegisterCommand("EnableBF", CmdEnableBF);
    RegisterCommand("SetBFPath", CmdSetBFPath);
    RegisterCommand("SetDBPath", CmdSetDBPath);
    RegisterCommand("SetDFPath", CmdSetDFPath);
    RegisterCommand("OpenBF", CmdOpenBF);
    RegisterCommand("OpenBFS", CmdOpenBFS);
    RegisterCommand("ForceBF", CmdOpenBF);
    RegisterCommand("CloseBF", CmdCloseBF);
    RegisterCommand("OpenBigFile", CmdOpenBF);
    RegisterCommand("CloseBigFile", CmdCloseBF);
    RegisterCommand("LoadBigFile", CmdOpenBF);
    RegisterCommand("CloneClass", CmdNoopOk);

    // Resource loaders (0x0068A9C0).
    RegisterCommand("LoadFOnt", CmdLoadFont);
    RegisterCommand("RemoveFOnt", CmdNoopOk);
    RegisterCommand("LoadObjectLib", CmdLoadObjectLib);
    RegisterCommand("RemoveObjectLib", CmdNoopOk);
    RegisterCommand("LoadMaterialLib", CmdLoadMaterialLib);
    RegisterCommand("RemoveMaterialLib", CmdNoopOk);
    RegisterCommand("AddMaterialLib", CmdAddMaterialLib);
    RegisterCommand("LoadSysRtc", CmdLoadSysRtc);
    RegisterCommand("RemoveSysRtc", CmdNoopOk);
    RegisterCommand("LoadRefWorld", CmdNoopOk);

    // Input, network, movie & renderer config (0x0068A9C0, 0x00693F40, 0x007A7F00, 0x0076FFE0, 0x0081E340).
    RegisterCommand("AddJoyStick", CmdAddJoyStick);
    RegisterCommand("AddIGACell", CmdNoopOk);
    RegisterCommand("StartNetwork", CmdStartNetwork);
    RegisterCommand("PlayMOVie", CmdPlayMovie);
    RegisterCommand("DisableMOvie", CmdDisableMovie);
    RegisterCommand("SkipMOvie", CmdDisableMovie);
    RegisterCommand("SwitchFUllScreen", CmdNoopOk);
    RegisterCommand("SwitchScreenMode", CmdNoopOk);
    RegisterCommand("EnableVSYnc", CmdEnableVsync);
    RegisterCommand("EnableBloomEffect", CmdEnableBloom);
    RegisterCommand("SetGammaRamp", CmdNoopOk);
    RegisterCommand("SetBrightness", CmdNoopOk);
    RegisterCommand("SetContrast", CmdNoopOk);
    RegisterCommand("SetGAmma", CmdNoopOk);
    RegisterCommand("DeltaTime", CmdNoopOk);
    RegisterCommand("DisableConsole", CmdDisableConsole);
    RegisterCommand("DisableIngameConsole", CmdNoopOk);
    RegisterCommand("DisableAssert", CmdNoopOk);
    RegisterCommand("DisableMUsic", CmdNoopOk);
    RegisterCommand("DisableFileMirroring", CmdNoopOk);
    RegisterCommand("EnableL2R2", CmdNoopOk);
    RegisterCommand("EnableDebugViewport", CmdNoopOk);
    RegisterCommand("EnablePopupMenu", CmdNoopOk);
    RegisterCommand("SetLanguage", CmdSetLanguage);
    RegisterCommand("FreeLanguage", CmdNoopOk);
    RegisterCommand("PutParameter", CmdPutParameter);
    RegisterCommand("ReadParameters", CmdNoopOk);

    // Boot / menu / game script commands (0x00546480 and game managers).
    RegisterCommand("SetGameTSCFolder", CmdSetGameTSCFolder);
    RegisterCommand("SetJob", CmdSetJob);
    RegisterCommand("AddLangDefine", CmdAddLangDefine);
    RegisterCommand("SkipStartLangDialog", CmdNoopOk);
    RegisterCommand("LoadINPUT", CmdNoopOk);
    RegisterCommand("SetLanguageAuto", CmdSetLanguageAuto);
    RegisterCommand("InitLanguageMC", CmdNoopOk);
    RegisterCommand("InstallGameFiles", CmdNoopOk);
    RegisterCommand("StartIGA", CmdNoopOk);
    RegisterCommand("InitEnumFiles", CmdNoopOk);
    RegisterCommand("SetLoadingStep", CmdSetLoadingStep);
    RegisterCommand("StartLoadingLEVEL", CmdStartLoadingLevel);
    RegisterCommand("EndLoadingLEVEL", CmdNoopOk);
    RegisterCommand("PlayLevel", CmdPlayLevel);
    RegisterCommand("AddLevel", CmdAddLevel);
    RegisterCommand("AddStreamLevel", CmdAddStreamLevel);
    RegisterCommand("AddLevelMenu", CmdAddLevelMenu);
    RegisterCommand("AddCharacter", CmdAddCharacter);
    RegisterCommand("InitGameMgr", CmdInitGameMgr);
    RegisterCommand("InitEmptySave", CmdInitEmptySave);
    RegisterCommand("ForceCDLoadingDraw", CmdNoopOk);
    RegisterCommand("EnableDebugTools", CmdNoopOk);
    RegisterCommand("ActiveTeleport", CmdNoopOk);
    RegisterCommand("CreatGlobalInGameDatas", CmdNoopOk);
    RegisterCommand("StartMENUDefinition", CmdNoopOk);
    RegisterCommand("EndMENURessourceParsing", CmdNoopOk);
    RegisterCommand("MENUSTyleTextStruct", CmdNoopOk);
    RegisterCommand("MENUSTyleTextStructDim", CmdNoopOk);
    RegisterCommand("MENUStyleBitmapColor", CmdNoopOk);
    RegisterCommand("MENUStyleBox", CmdNoopOk);
    RegisterCommand("CLONEClassDone", CmdNoopOk);
    RegisterCommand("EndOfParsingTSC", CmdNoopOk);
    RegisterCommand("EndOfScriptStreamedBigfile", CmdNoopOk);
    RegisterCommand("AddMusic", CmdNoopOk);
    RegisterCommand("AddRTC", CmdNoopOk);
    RegisterCommand("AddMISSION", CmdNoopOk);
    RegisterCommand("AddNewTrophy", CmdNoopOk);
    RegisterCommand("AddConditionTrophy", CmdNoopOk);
    RegisterCommand("AddVibration", CmdNoopOk);
    RegisterCommand("AddHighVibrationKey", CmdNoopOk);
    RegisterCommand("AddLowVibrationKey", CmdNoopOk);
    RegisterCommand("AddVehicleInfo", CmdAddVehicleInfo);
    RegisterCommand("AddVehicleParams", CmdAddVehicleParams);
    RegisterCommand("AddVehicleColor", CmdAddVehicleColor);
    RegisterCommand("AddVehicleGPS", CmdAddVehicleGPS);
    RegisterCommand("AddVehicleUnlock", CmdAddVehicleUnlock);
    RegisterCommand("AddVehicleInterfaceParams", CmdAddVehicleInterfaceParams);
    RegisterCommand("VehiclePP", CmdNoopOk);
    RegisterCommand("EndOfVehiclePP", CmdNoopOk);
}

} // namespace console
} // namespace fuelgx
