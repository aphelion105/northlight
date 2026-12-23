// Keeps docs/x64-vulkan-parity.md complete: one row per D3D9 settings key the layer follows, the layer extras and the
// keyless families. Usage: vklayer-parity-inventory <tracker.md>   |   vklayer-parity-inventory --dump
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "../src/vklayer/layer_settings_fields.h"
#include "../src/vklayer/vklayer_logic.h"

static int failures = 0;
#define FAIL(...) do { std::printf("FAIL: " __VA_ARGS__); std::printf("\n"); ++failures; } while (0)

namespace {
struct Expected {
    std::map<std::string, std::string> inScope;    // key name -> "file / section"
    std::map<std::string, std::string> outOfScope; // hidden by the layer's panel filter
    std::map<std::string, std::string> today;      // key name -> running | gated | not built (layer panel filter)
};

std::string layerToday(const NorthlightSettings::Field& f) {
    auto a = f;
    if (nlvk::availableLayerSetting(a, nlvk::Evidence{})) return "running";
    auto b = f;
    return nlvk::availableLayerSetting(b, nlvk::Evidence::all()) ? "gated" : "not built";
}

Expected expectedKeys() {
    using namespace NorthlightSettings;
    Expected e;
    const auto fields = schema(factoryDocuments(), factoryDocuments(), Config{}, "", "native,dxvk,dxvk2,legacy", "", true, false, {}, false);
    std::set<std::string> retired;
    for (const auto& r : NorthlightQuality::Retired) retired.insert(r.name);
    for (const auto& f : fields) {
        if (f.key.empty() || retired.count(f.key)) continue;
        auto copy = f;
        nlvk::availableLayerSetting(copy, nlvk::Evidence{});
        const std::string where = std::string(FileNames[f.file]) + (f.section.empty() ? "" : " [" + f.section + "]");
        // Per-area RegionalSlime fields use the area id as key: the unit is the section name, counted once.
        const std::string name = f.section == "RegionalSlime" ? "RegionalSlime" : f.key;
        auto& target = copy.hidden ? e.outOfScope : e.inScope;
        target.emplace(name, where);
        if (!copy.hidden) e.today.emplace(name, layerToday(f));
    }
    // A tracker unit even when the documents name no liquid area.
    e.inScope.emplace("RegionalSlime", "water.ini [RegionalSlime]");
    {NorthlightSettings::Field slime; slime.file = WaterFile; slime.section = "RegionalSlime"; slime.key = "RegionalSlime"; e.today.emplace("RegionalSlime", layerToday(slime));}
    // Layer extras (Native Vulkan is the reference for these only).
    for (const char* extra : {"Puddles", "PuddleFillSeconds", "PuddleDrySeconds", "ShortReflectionDistance"})
    {
        e.inScope.emplace(extra, "water.ini [Water]");
        NorthlightSettings::Field x; x.file = WaterFile; x.section = "Water"; x.key = extra; e.today.emplace(extra, layerToday(x));
    }
    // Keys the D3D9 water core reads from water.ini but the D3D9 panel leaves out.
    for (const char* extra : {"ScreenReflections", "ReflectionProducer", "RainRingStrength", "RegionalSlimeStrength"})
    {
        if (!e.inScope.emplace(extra, "water.ini [Water]").second) FAIL("the D3D9 schema lists `%s`", extra);
        NorthlightSettings::Field x; x.file = WaterFile; x.section = "Water"; x.key = extra; e.today.emplace(extra, layerToday(x));
    }
    for (auto it = e.inScope.begin(); it != e.inScope.end();) it = e.outOfScope.count(it->first) ? e.inScope.erase(it) : std::next(it);
    return e;
}

// The water keys of the schema the layer opts in to must be exactly the expected ones, whatever liquid areas the files name.
void checkLayerWater(const Expected& expected) {
    using namespace NorthlightSettings;
    auto docs = factoryDocuments();
    docs[WaterFile] = Document(docs[WaterFile].bytes() + "[RegionalSlime]\ndefault=0.2\n1497=0.6\n990001=0.4\n");
    const auto fields = schema(docs, docs, Config{}, "", "native", "", true, true, {}, true, nullptr, true);
    std::map<std::string, std::string> layer, wanted;
    std::set<std::string> areas;
    for (auto f : fields) {
        if (f.file != WaterFile) continue;
        nlvk::availableLayerSetting(f, nlvk::Evidence{});
        if (f.hidden) FAIL("the layer hides `%s`", f.key.c_str());
        const bool area = f.section == "RegionalSlime";
        if (area) areas.insert(f.key);
        const std::string name = area ? "RegionalSlime" : f.key;
        if (!layer.emplace(name, std::string(FileNames[f.file]) + " [" + f.section + "]").second && !area)
            FAIL("the layer schema lists `%s` twice", name.c_str());
        const auto today = expected.today.find(name);
        if (today != expected.today.end() && today->second != layerToday(f))
            FAIL("`%s` is '%s' in the layer schema, expected '%s'", name.c_str(), layerToday(f).c_str(), today->second.c_str());
    }
    for (const char* id : {"default", "1497", "990001"}) if (!areas.count(id)) FAIL("the layer schema has no slime area %s", id);
    for (const auto& [k, v] : expected.inScope) if (v.rfind("water.ini ", 0) == 0) wanted.emplace(k, v);
    for (const auto& [k, v] : wanted) if (!layer.count(k) || layer.at(k) != v) FAIL("the layer schema lacks `%s` (%s)", k.c_str(), v.c_str());
    for (const auto& [k, v] : layer) if (!wanted.count(k)) FAIL("the layer schema has unexpected `%s` (%s)", k.c_str(), v.c_str());
    std::printf("layer water settings: %zu\n", layer.size());
    if (layer.size() != 33) FAIL("expected 33 water settings");
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
    return s.substr(i);
}
std::string lower(std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; }
std::string unquote(std::string s) {
    s = trim(s);
    if (s.size() >= 2 && s.front() == '`' && s.back() == '`') s = s.substr(1, s.size() - 2);
    return s;
}

struct Row { std::vector<std::string> cells; };
struct Section { std::vector<std::string> lines; std::vector<Row> header, rows; };

// The key table lives in a sibling document. Expand only its link in Settings keys
// so the same schema, receipt and wording checks cover both parts of the tracker.
std::string readTracker(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) { FAIL("cannot open %s", path.string().c_str()); return {}; }
    std::ostringstream text;
    bool settings = false;
    for (std::string line; std::getline(in, line);) {
        text << line << '\n';
        if (line.rfind("## ", 0) == 0) settings = trim(line.substr(3)) == "Settings keys";
        if (!settings || line.empty() || line.front() != '[') continue;
        const auto dest = line.find("](");
        if (dest == std::string::npos || trim(line.substr(dest)) != "](vulkan.parity.keys.md)") {
            FAIL("unexpected settings key table link: %s", line.c_str());
            continue;
        }
        const auto file = path.parent_path() / "vulkan.parity.keys.md";
        std::ifstream keys(file);
        if (!keys) { FAIL("cannot open %s", file.string().c_str()); continue; }
        text << keys.rdbuf() << '\n';
    }
    return text.str();
}

std::map<std::string, Section> parse(const std::string& text) {
    std::istringstream in(text);
    std::map<std::string, Section> out;
    std::string line, current;
    while (std::getline(in, line)) {
        if (line.rfind("## ", 0) == 0) { current = trim(line.substr(3)); out[current]; continue; }
        if (current.empty()) continue;
        auto& s = out[current];
        s.lines.push_back(line);
        if (line.empty() || line[0] != '|') continue;
        Row r;
        std::string cell;
        std::stringstream ss(line.substr(1));
        while (std::getline(ss, cell, '|')) r.cells.push_back(trim(cell));
        if (!r.cells.empty() && r.cells.back().empty()) r.cells.pop_back();
        bool rule = !r.cells.empty();
        for (const auto& c : r.cells) for (char ch : c) if (ch != '-' && ch != ':' && ch != ' ') rule = false;
        if (rule) continue;
        (s.header.empty() ? s.header : s.rows).push_back(r);
    }
    return out;
}

bool knownFamily(const std::string& name) {
    for (unsigned i = 0; i < unsigned(nlvk::Family::Count); ++i) if (name == nlvk::familyName(nlvk::Family(i))) return true;
    return false;
}
bool knownStatus(const std::string& s) {
    return s == "Pending" || s == "Matched" || s == "Approximated" || s == "Dropped (signed off)";
}
std::set<std::string> acceptedNames() {
    std::set<std::string> out;
    for (unsigned i = 0; i < unsigned(nlvk::Family::Count); ++i) if (nlvk::familyAccepted[i]) out.insert(nlvk::familyName(nlvk::Family(i)));
    return out;
}
size_t wordCount(const std::string& s) {
    std::istringstream in(s);
    std::string w;
    size_t n = 0;
    while (in >> w) ++n;
    return n;
}
// Families that have at least one row in the Receipts table; filled before any row is checked.
std::set<std::string> receiptFamilies;

// A table's header must carry exactly the columns the checks below index by position.
void checkHeader(const char* where, const Section& s, const std::vector<std::string>& cols) {
    if (s.header.empty()) { FAIL("%s: no table header", where); return; }
    const auto& h = s.header[0].cells;
    if (h.size() != cols.size()) { FAIL("%s: header has %zu columns, expected %zu", where, h.size(), cols.size()); return; }
    for (size_t i = 0; i < cols.size(); ++i)
        if (lower(h[i]) != lower(cols[i])) FAIL("%s: column %zu is '%s', expected '%s'", where, i + 1, h[i].c_str(), cols[i].c_str());
}
// Status rules from the tracker's "Status and acceptance" section. Notes of a Dropped or Approximated row need a written reason.
void checkRow(const std::string& where, const Row& r, size_t familyCol, size_t statusCol, size_t notesCol) {
    if (r.cells.size() <= std::max({familyCol, statusCol, notesCol})) { FAIL("%s: row `%s` has too few columns", where.c_str(), r.cells.empty() ? "" : r.cells[0].c_str()); return; }
    const std::string& key = r.cells[0];
    const std::string& family = r.cells[familyCol];
    const std::string& status = r.cells[statusCol];
    const std::string notes = trim(r.cells[notesCol]);
    if (!knownFamily(family)) FAIL("%s: `%s` has unknown family '%s'", where.c_str(), key.c_str(), family.c_str());
    if (!knownStatus(status)) FAIL("%s: `%s` has unknown status '%s'", where.c_str(), key.c_str(), status.c_str());
    const bool accepted = acceptedNames().count(family) != 0;
    if (status == "Pending" && accepted) FAIL("%s: `%s` is Pending but family '%s' is accepted", where.c_str(), key.c_str(), family.c_str());
    if (status == "Matched" && !accepted) FAIL("%s: `%s` is Matched but family '%s' is not accepted", where.c_str(), key.c_str(), family.c_str());
    if (status == "Matched" && !receiptFamilies.count(family)) FAIL("%s: `%s` is Matched but the Receipts table has no row for '%s'", where.c_str(), key.c_str(), family.c_str());
    if (status == "Approximated" && (notes.size() < 20 || wordCount(notes) < 3)) FAIL("%s: `%s` is Approximated without a stated difference", where.c_str(), key.c_str());
    if (status.rfind("Dropped", 0) == 0 && (notes.size() < 20 || wordCount(notes) < 3)) FAIL("%s: `%s` is Dropped without a reason", where.c_str(), key.c_str());
}
} // namespace

int main(int argc, char** argv) {
    const auto expected = expectedKeys();
    if (argc >= 2 && std::string(argv[1]) == "--dump") {
        for (const auto& [k, v] : expected.inScope) std::printf("in\t%s\t%s\t%s\n", k.c_str(), v.c_str(), expected.today.at(k).c_str());
        for (const auto& [k, v] : expected.outOfScope) std::printf("out\t%s\t%s\n", k.c_str(), v.c_str());
        return 0;
    }
    if (argc < 2) { std::printf("usage: vklayer-parity-inventory <tracker.md> | --dump\n"); return 2; }
    checkLayerWater(expected);
    const std::string text = readTracker(argv[1]);
    if (failures) return 1;
    const auto doc = parse(text);
    auto need = [&](const char* heading) -> const Section* {
        auto it = doc.find(heading);
        if (it == doc.end()) { FAIL("tracker has no '## %s' section", heading); return nullptr; }
        return &it->second;
    };

    // Receipts (AC-16): the table template, and the families that already have a receipt row.
    if (auto s = need("Receipts")) {
        const std::vector<std::string> cols = {"Family", "Client SHA-256", "Layer DLL hash", "Shader manifest hash", "GPU/driver", "Scene", "Resolution", "Settings", "Receipt file"};
        checkHeader("receipts table", *s, cols);
        for (const auto& r : s->rows) {
            if (r.cells.size() != cols.size()) { FAIL("receipts table: row has %zu cells, expected %zu", r.cells.size(), cols.size()); continue; }
            for (const auto& c : r.cells) if (trim(c).empty()) FAIL("receipts table: row for '%s' has an empty cell", r.cells[0].c_str());
            if (!knownFamily(r.cells[0])) FAIL("receipts table: unknown family '%s'", r.cells[0].c_str());
            receiptFamilies.insert(r.cells[0]);
        }
    }

    // Key table.
    if (auto s = need("Settings keys")) {
        checkHeader("key table", *s, {"Key", "File / section", "Family", "Layer today", "Status", "Notes"});
        std::set<std::string> seen;
        for (const auto& r : s->rows) {
            if (r.cells.empty()) continue;
            const std::string key = unquote(r.cells[0]);
            if (!seen.insert(key).second) FAIL("key table lists `%s` twice", key.c_str());
            checkRow("key table", r, 2, 4, 5);
            if (r.cells.size() < 6) continue;
            const auto today = expected.today.find(key);
            if (today != expected.today.end() && r.cells[3] != today->second)
                FAIL("key table: `%s` says layer-today '%s' but the layer's panel filter gives '%s'", key.c_str(), r.cells[3].c_str(), today->second.c_str());
            const auto where = expected.inScope.find(key);
            // Per-zone and per-region keys repeat under many sections; the tracker writes "<file> [per zone]" and only the file is compared.
            const std::string cell = r.cells[1];
            const bool perArea = cell.size() > 10 && (cell.find(" [per zone]") != std::string::npos || cell.find(" [per region]") != std::string::npos);
            const std::string wantFile = where == expected.inScope.end() ? "" : where->second.substr(0, where->second.find(" ["));
            if (where != expected.inScope.end() && (perArea ? cell.substr(0, cell.find(" [")) != wantFile : cell != where->second))
                FAIL("key table: `%s` says file/section '%s' but the schema has '%s'", key.c_str(), cell.c_str(), where->second.c_str());
        }
        int missing = 0, extra = 0;
        for (const auto& [k, v] : expected.inScope) if (!seen.count(k)) { FAIL("key table is missing `%s` (%s)", k.c_str(), v.c_str()); ++missing; }
        for (const auto& k : seen) if (!expected.inScope.count(k)) { FAIL("key table has unexpected `%s`", k.c_str()); ++extra; }
        std::printf("key table: %zu expected, %d missing, %d unexpected\n", expected.inScope.size(), missing, extra);
    }

    // Keyless families.
    if (auto s = need("Keyless families")) {
        checkHeader("keyless table", *s, {"Feature", "Family", "Status", "Notes"});
        for (const auto& r : s->rows) checkRow("keyless table", r, 1, 2, 3);
        for (const char* name : {"screen-space colour bounce", "SDR bloom", "quest markers", "sky lightning", "character/menu backdrop composite",
                                 "surface glints", "world rain streaks with mist suppression"}) {
            bool found = false;
            for (const auto& r : s->rows) if (!r.cells.empty() && lower(r.cells[0]).find(lower(name)) != std::string::npos) found = true;
            if (!found) FAIL("keyless table has no row for '%s'", name);
        }
    }

    // Out of scope.
    if (auto s = need("Out of scope, revisit later")) {
        checkHeader("out-of-scope table", *s, {"Key", "File / section", "Alternative"});
        std::set<std::string> seen;
        for (const auto& r : s->rows) {
            if (r.cells.size() < 3) { FAIL("out-of-scope row too short"); continue; }
            seen.insert(unquote(r.cells[0]));
            const auto where = expected.outOfScope.find(unquote(r.cells[0]));
            if (where != expected.outOfScope.end() && r.cells[1] != where->second)
                FAIL("out-of-scope `%s` says file/section '%s' but the schema has '%s'", r.cells[0].c_str(), r.cells[1].c_str(), where->second.c_str());
            if (trim(r.cells[2]).empty()) FAIL("out-of-scope `%s` has no alternative", r.cells[0].c_str());
        }
        for (const auto& [k, v] : expected.outOfScope) if (!seen.count(k)) FAIL("out-of-scope table is missing `%s` (%s)", k.c_str(), v.c_str());
        for (const auto& k : seen) if (!expected.outOfScope.count(k)) FAIL("out-of-scope table has unexpected `%s`", k.c_str());
    }

    // Accepted families must equal nlvk::familyAccepted.
    if (auto s = need("Accepted families")) {
        std::set<std::string> listed, accepted;
        for (const auto& l : s->lines) if (l.rfind("- ", 0) == 0) {
            const auto n = trim(l.substr(2));
            if (knownFamily(n)) listed.insert(n);
            else if (n != "None yet.") FAIL("'Accepted families' lists '%s', which is not a family name (use the nlvk::familyName text or 'None yet.')", n.c_str());
        }
        accepted = acceptedNames();
        if (listed != accepted) FAIL("tracker 'Accepted families' (%zu) differs from nlvk::familyAccepted (%zu)", listed.size(), accepted.size());
    }

    // Client patches and receipts (AC-15, AC-16).
    if (auto s = need("Client code patches")) {
        std::string h;
        for (const auto& c : s->header.empty() ? Row{} .cells : s->header[0].cells) h += lower(c) + "|";
        for (const char* col : {"purpose", "measured benefit", "signature", "verified client build"})
            if (h.find(col) == std::string::npos) FAIL("patch table lacks column '%s'", col);
        for (const auto& r : s->rows) {
            for (const auto& c : r.cells) if (trim(c).empty()) FAIL("patch row has an empty cell");
        }
    }
    need("Gate");
    need("Delivery order");

    // AC-19: the reference is the D3D9 proxy.
    const std::string low = lower(text);
    for (const char* phrase : {"serves as the reference", "supplies the comparison contract", "against native vulkan",
                               "on each backend", "terrainweather=auto", "equipmentfog = 1"})
        if (low.find(phrase) != std::string::npos) FAIL("tracker still says '%s'", phrase);
    if (low.find("d3d9") == std::string::npos) FAIL("tracker never names the D3D9 proxy");

    std::printf(failures ? "vklayer parity inventory: %d failure(s)\n" : "vklayer parity inventory: all checks passed\n", failures);
    return failures ? 1 : 0;
}
