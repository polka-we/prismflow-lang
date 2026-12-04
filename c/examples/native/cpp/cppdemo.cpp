/* A native module in C++.   Build: c++ -shared -fPIC -O2 -std=c++11 -I../../../include cppdemo.cpp -o cppdemo.so */
#include <algorithm>
#include <string>
#include <vector>
#include "prism_ext.h"

static PrismV sort_floats(PrismCtx *c, int, const PrismV *a) {
    std::vector<double> v(prism_length(c, a[0]));
    prism_read_floats(c, a[0], v.data(), v.size());
    std::sort(v.begin(), v.end());
    return prism_floats(c, v.data(), v.size());
}
static PrismV join(PrismCtx *c, int, const PrismV *a) {   /* join(array_of_strings, sep) */
    size_t n = prism_length(c, a[0]), sl;
    const char *sep = prism_get_str(c, a[1], &sl);
    std::string out, sp(sep, sl);
    for (size_t i = 0; i < n; i++) {
        size_t l; const char *s = prism_get_str(c, prism_index(c, a[0], i), &l);
        if (i) out += sp;
        out.append(s, l);
    }
    return prism_str(c, out.data(), out.size());
}
static PrismV word_count(PrismCtx *c, int, const PrismV *a) {   /* word_count(text) -> object word: count */
    size_t l; const char *s = prism_get_str(c, a[0], &l);
    std::vector<std::pair<std::string, long long>> w;
    std::string cur;
    for (size_t i = 0; i <= l; i++) {
        if (i < l && s[i] != ' ' && s[i] != '\n') { cur += s[i]; continue; }
        if (cur.empty()) continue;
        auto it = std::find_if(w.begin(), w.end(), [&](const std::pair<std::string, long long> &p) { return p.first == cur; });
        if (it == w.end()) w.push_back({cur, 1}); else it->second++;
        cur.clear();
    }
    PrismV o = prism_object(c);
    for (auto &p : w) prism_set_field(c, o, p.first.c_str(), prism_int(c, p.second));
    return o;
}
static void init(PrismReg *r) { prism_add(r, "sort_floats", sort_floats); prism_add(r, "join", join); prism_add(r, "word_count", word_count); }
PRISM_MODULE(init)
