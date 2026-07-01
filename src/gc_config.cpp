// SPDX-License-Identifier: 0BSD
//
// gc_config.cpp — see gc_config.h. Translates the Config model to/from a
// gc::json::Value tree.

#include "gc_config.h"
#include "gc_json.h"
#include <cstdlib>
#include <cstdio>
#include <cctype>

namespace gc {
using json::Value;

// ── enum <-> string ──────────────────────────────────────────────────────────
namespace {

const char *algoKindStr(AlgoKind k)
{
    switch (k) {
        case AlgoKind::Sum: return "sum";  case AlgoKind::Xor: return "xor";
        case AlgoKind::Crc: return "crc";  case AlgoKind::Fletcher: return "fletcher";
        case AlgoKind::Adler32: return "adler32";
    }
    return "crc";
}
AlgoKind algoKindFrom(const std::string &s)
{
    if (s == "sum") return AlgoKind::Sum;
    if (s == "xor") return AlgoKind::Xor;
    if (s == "fletcher") return AlgoKind::Fletcher;
    if (s == "adler32") return AlgoKind::Adler32;
    return AlgoKind::Crc;
}
const char *addrModeStr(AddrMode m) { return m == AddrMode::MemoryAddress ? "memory" : "file"; }
AddrMode    addrModeFrom(const std::string &s) { return s == "memory" ? AddrMode::MemoryAddress : AddrMode::FileOffset; }

const char *verifyStr(VerifyMode v)
{
    switch (v) { case VerifyMode::EqualConstant: return "constant";
                 case VerifyMode::SumToZero:    return "sumzero";
                 default:                        return "stored"; }
}
VerifyMode verifyFrom(const std::string &s)
{
    if (s == "constant") return VerifyMode::EqualConstant;
    if (s == "sumzero")  return VerifyMode::SumToZero;
    return VerifyMode::EqualStored;
}
const char *correctStr(CorrectMode c)
{
    switch (c) { case CorrectMode::CompensationWord: return "compensation";
                 case CorrectMode::CrcSolve:        return "crcsolve";
                 default:                            return "store"; }
}
CorrectMode correctFrom(const std::string &s)
{
    if (s == "compensation") return CorrectMode::CompensationWord;
    if (s == "crcsolve")     return CorrectMode::CrcSolve;
    return CorrectMode::StoreValue;
}

// ── scalar helpers ───────────────────────────────────────────────────────────
std::string hex(uint64_t v) { char b[24]; std::snprintf(b, sizeof b, "0x%llX", (unsigned long long)v); return b; }

uint64_t u64(const Value *v, uint64_t def)
{
    if (!v) return def;
    if (v->isStr()) return std::strtoull(v->str.c_str(), nullptr, 0);  // "0x.." or decimal
    if (v->isNum()) return uint64_t(v->num);
    return def;
}
int      i32 (const Value *v, int def)  { return v && v->isNum() ? int(v->num) : def; }
bool     bl  (const Value *v, bool def) { return v && v->isBool() ? v->b : def; }
std::string st(const Value *v, const std::string &def) { return v && v->isStr() ? v->str : def; }

std::string bytesToHex(const std::vector<uint8_t> &b)
{
    static const char *H = "0123456789ABCDEF";
    std::string s; s.reserve(b.size() * 2);
    for (uint8_t x : b) { s.push_back(H[x >> 4]); s.push_back(H[x & 0xF]); }
    return s;
}
int hv(char c)
{
    if (c>='0'&&c<='9') return c-'0';
    if (c>='a'&&c<='f') return c-'a'+10;
    if (c>='A'&&c<='F') return c-'A'+10;
    return -1;
}
std::vector<uint8_t> hexToBytes(const std::string &s)
{
    std::vector<uint8_t> out;
    for (size_t i = 0; i + 1 < s.size(); i += 2) {
        int hi = hv(s[i]), lo = hv(s[i+1]);
        if (hi < 0 || lo < 0) break;
        out.push_back(uint8_t((hi << 4) | lo));
    }
    return out;
}

// ── model → json ─────────────────────────────────────────────────────────────
Value algoToJson(const AlgoSpec &a)
{
    Value v = Value::makeObj();
    v.set("kind",  Value::makeStr(algoKindStr(a.kind)));
    v.set("width", Value::makeNum(a.width));
    if (a.kind == AlgoKind::Crc) {
        v.set("poly",   Value::makeStr(hex(a.poly)));
        v.set("init",   Value::makeStr(hex(a.init)));
        v.set("refIn",  Value::makeBool(a.refIn));
        v.set("refOut", Value::makeBool(a.refOut));
        v.set("xorOut", Value::makeStr(hex(a.xorOut)));
    }
    if (a.kind == AlgoKind::Sum || a.kind == AlgoKind::Xor) {
        v.set("wordWise",  Value::makeBool(a.wordWise));
        v.set("bigEndian", Value::makeBool(a.bigEndian));
        if (a.kind == AlgoKind::Sum)
            v.set("twosComplement", Value::makeBool(a.twosComplement));
    }
    return v;
}
Value storeToJson(const StoreSpec &s)
{
    Value v = Value::makeObj();
    v.set("mode",      Value::makeStr(addrModeStr(s.mode)));
    v.set("offset",    Value::makeStr(hex(s.offset)));
    v.set("width",     Value::makeNum(s.width));
    v.set("bigEndian", Value::makeBool(s.bigEndian));
    return v;
}
Value defToJson(const ChecksumDef &d)
{
    Value v = Value::makeObj();
    v.set("name", Value::makeStr(d.name));
    v.set("algo", algoToJson(d.algo));
    Value regs = Value::makeArr();
    for (const Region &r : d.regions) {
        Value rv = Value::makeObj();
        rv.set("mode",   Value::makeStr(addrModeStr(r.mode)));
        rv.set("start",  Value::makeStr(hex(r.start)));
        rv.set("length", Value::makeStr(hex(r.length)));
        regs.push(std::move(rv));
    }
    v.set("regions", std::move(regs));
    v.set("store", storeToJson(d.store));
    v.set("verify", Value::makeStr(verifyStr(d.verify)));
    v.set("constantTarget", Value::makeStr(hex(d.constantTarget)));
    v.set("correct", Value::makeStr(correctStr(d.correct)));
    v.set("compensation", storeToJson(d.compensation));
    v.set("excludeStoreFromRegion", Value::makeBool(d.excludeStoreFromRegion));
    v.set("enabled", Value::makeBool(d.enabled));
    return v;
}

// ── json → model ─────────────────────────────────────────────────────────────
AlgoSpec algoFromJson(const Value *v)
{
    AlgoSpec a;
    if (!v) return a;
    a.kind  = algoKindFrom(st(v->find("kind"), "crc"));
    a.width = i32(v->find("width"), 32);
    a.poly  = u64(v->find("poly"),  a.poly);
    a.init  = u64(v->find("init"),  a.init);
    a.refIn = bl(v->find("refIn"),  a.refIn);
    a.refOut= bl(v->find("refOut"), a.refOut);
    a.xorOut= u64(v->find("xorOut"),a.xorOut);
    a.wordWise = bl(v->find("wordWise"), a.wordWise);
    a.bigEndian = bl(v->find("bigEndian"), a.bigEndian);
    a.twosComplement = bl(v->find("twosComplement"), a.twosComplement);
    return a;
}
StoreSpec storeFromJson(const Value *v)
{
    StoreSpec s;
    if (!v) return s;
    s.mode      = addrModeFrom(st(v->find("mode"), "file"));
    s.offset    = u64(v->find("offset"), 0);
    s.width     = i32(v->find("width"), 32);
    s.bigEndian = bl(v->find("bigEndian"), false);
    return s;
}
ChecksumDef defFromJson(const Value *v)
{
    ChecksumDef d;
    if (!v) return d;
    d.name = st(v->find("name"), "");
    d.algo = algoFromJson(v->find("algo"));
    if (const Value *regs = v->find("regions"); regs && regs->isArr())
        for (const Value &rv : regs->arr) {
            Region r;
            r.mode   = addrModeFrom(st(rv.find("mode"), "file"));
            r.start  = u64(rv.find("start"), 0);
            r.length = u64(rv.find("length"), 0);
            d.regions.push_back(r);
        }
    d.store = storeFromJson(v->find("store"));
    d.verify = verifyFrom(st(v->find("verify"), "stored"));
    d.constantTarget = u64(v->find("constantTarget"), 0);
    d.correct = correctFrom(st(v->find("correct"), "store"));
    d.compensation = storeFromJson(v->find("compensation"));
    d.excludeStoreFromRegion = bl(v->find("excludeStoreFromRegion"), true);
    d.enabled = bl(v->find("enabled"), true);
    return d;
}

} // namespace

std::string saveConfig(const Config &cfg)
{
    Value root = Value::makeObj();
    root.set("schemaVersion", Value::makeNum(cfg.schemaVersion));
    Value profs = Value::makeArr();
    for (const Profile &p : cfg.profiles) {
        Value pv = Value::makeObj();
        pv.set("name", Value::makeStr(p.name));

        Value mv = Value::makeObj();
        mv.set("sizeMin", Value::makeStr(hex(p.match.sizeMin)));
        mv.set("sizeMax", Value::makeStr(hex(p.match.sizeMax)));
        Value magics = Value::makeArr();
        for (const MagicRule &mg : p.match.magics) {
            Value gv = Value::makeObj();
            gv.set("offset", Value::makeStr(hex(mg.offset)));
            gv.set("bytesHex", Value::makeStr(bytesToHex(mg.bytes)));
            magics.push(std::move(gv));
        }
        mv.set("magics", std::move(magics));
        mv.set("functionFilter", Value::makeStr(p.match.functionFilter));
        pv.set("match", std::move(mv));

        Value mapv = Value::makeArr();
        for (const MapSegment &s : p.mapping) {
            Value sv = Value::makeObj();
            sv.set("baseAddr", Value::makeStr(hex(s.baseAddr)));
            sv.set("fileOff",  Value::makeStr(hex(s.fileOff)));
            sv.set("size",     Value::makeStr(hex(s.size)));
            mapv.push(std::move(sv));
        }
        pv.set("mapping", std::move(mapv));

        Value defs = Value::makeArr();
        for (const ChecksumDef &d : p.defs) defs.push(defToJson(d));
        pv.set("defs", std::move(defs));

        profs.push(std::move(pv));
    }
    root.set("profiles", std::move(profs));
    return json::dump(root, 2);
}

bool loadConfig(const std::string &jsonText, Config *out, std::string *err)
{
    Value root;
    if (!json::parse(jsonText, &root, err)) return false;
    Config cfg;
    cfg.schemaVersion = i32(root.find("schemaVersion"), 1);
    if (const Value *profs = root.find("profiles"); profs && profs->isArr()) {
        for (const Value &pv : profs->arr) {
            Profile p;
            p.name = st(pv.find("name"), "");
            if (const Value *mv = pv.find("match")) {
                p.match.sizeMin = u64(mv->find("sizeMin"), 0);
                p.match.sizeMax = u64(mv->find("sizeMax"), 0);
                p.match.functionFilter = st(mv->find("functionFilter"), "");
                if (const Value *magics = mv->find("magics"); magics && magics->isArr())
                    for (const Value &gv : magics->arr) {
                        MagicRule mg;
                        mg.offset = u64(gv.find("offset"), 0);
                        if (const Value *t = gv.find("text"); t && t->isStr())
                            mg.bytes.assign(t->str.begin(), t->str.end());
                        else
                            mg.bytes = hexToBytes(st(gv.find("bytesHex"), ""));
                        p.match.magics.push_back(std::move(mg));
                    }
            }
            if (const Value *mapv = pv.find("mapping"); mapv && mapv->isArr())
                for (const Value &sv : mapv->arr) {
                    MapSegment s;
                    s.baseAddr = u64(sv.find("baseAddr"), 0);
                    s.fileOff  = u64(sv.find("fileOff"), 0);
                    s.size     = u64(sv.find("size"), 0);
                    p.mapping.push_back(s);
                }
            if (const Value *defs = pv.find("defs"); defs && defs->isArr())
                for (const Value &dv : defs->arr) p.defs.push_back(defFromJson(&dv));
            cfg.profiles.push_back(std::move(p));
        }
    }
    if (out) *out = std::move(cfg);
    return true;
}

} // namespace gc
