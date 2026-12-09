// onnxfix in.onnx out.onnx opset
// Makes an ONNX file the in-box Windows ML can load: folds external weights (the .data file beside it)
// into the file as raw_data, sets ir_version 10 -> 9 and the ai.onnx opset to <opset>. Nothing else changes.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
using Bytes = std::vector<uint8_t>;
static std::string g_dir;
static int g_opset = 19;
static int g_inlined = 0;

static uint64_t varint(const Bytes &b, size_t &i) {
  uint64_t v = 0; int s = 0;
  for (;;) { if (i >= b.size()) throw std::runtime_error("eof"); uint8_t x = b[i++]; v |= uint64_t(x & 0x7f) << s; if (!(x & 0x80)) break; s += 7; }
  return v;
}
static void putv(Bytes &o, uint64_t v) { while (v >= 0x80) { o.push_back(uint8_t(v | 0x80)); v >>= 7; } o.push_back(uint8_t(v)); }
static void putLen(Bytes &o, uint32_t field, const Bytes &body) { putv(o, (uint64_t(field) << 3) | 2); putv(o, body.size()); o.insert(o.end(), body.begin(), body.end()); }
struct Field { uint32_t f, w; size_t start, end, bodyStart; };  // [start,end) whole field; body for len-delimited
static std::vector<Field> fields(const Bytes &b, size_t from, size_t to) {
  std::vector<Field> out; size_t i = from;
  while (i < to) {
    size_t st = i; uint64_t tag = varint(b, i); Field f{uint32_t(tag >> 3), uint32_t(tag & 7), st, 0, 0};
    if (f.w == 0) varint(b, i); else if (f.w == 1) i += 8; else if (f.w == 5) i += 4;
    else if (f.w == 2) { uint64_t l = varint(b, i); f.bodyStart = i; i += size_t(l); } else throw std::runtime_error("wire type");
    f.end = i; out.push_back(f);
  }
  if (i != to) throw std::runtime_error("overrun");
  return out;
}
static Bytes slice(const Bytes &b, size_t a, size_t z) { return Bytes(b.begin() + a, b.begin() + z); }
static Bytes readFile(const std::string &p) { std::ifstream f(p, std::ios::binary); if (!f) throw std::runtime_error("open " + p); return Bytes(std::istreambuf_iterator<char>(f), {}); }
static std::map<std::string, Bytes> g_data;

static Bytes tensor(const Bytes &b, size_t from, size_t to) {
  Bytes o; bool external = false; std::map<std::string, std::string> kv;
  for (auto &f : fields(b, from, to)) {
    if (f.f == 14 && f.w == 0) { size_t i = f.start; varint(b, i); external = varint(b, i) == 1; continue; }
    if (f.f == 13 && f.w == 2) {
      std::string k, v;
      for (auto &e : fields(b, f.bodyStart, f.end)) {
        std::string s(b.begin() + e.bodyStart, b.begin() + e.end);
        if (e.f == 1) k = s; else if (e.f == 2) v = s;
      }
      kv[k] = v; continue;
    }
    Bytes part = slice(b, f.start, f.end); o.insert(o.end(), part.begin(), part.end());
  }
  if (external) {
    auto &d = g_data[kv["location"]];
    if (d.empty()) d = readFile(g_dir + kv["location"]);
    size_t off = kv.count("offset") ? std::stoull(kv["offset"]) : 0, len = kv.count("length") ? std::stoull(kv["length"]) : d.size() - off;
    if (off + len > d.size()) throw std::runtime_error("external range");
    putLen(o, 9, slice(d, off, off + len)); g_inlined++;
  }
  return o;
}
static Bytes graph(const Bytes &b, size_t from, size_t to) {
  Bytes o;
  for (auto &f : fields(b, from, to)) {
    if (f.f == 5 && f.w == 2) { putLen(o, 5, tensor(b, f.bodyStart, f.end)); continue; }
    Bytes part = slice(b, f.start, f.end); o.insert(o.end(), part.begin(), part.end());
  }
  return o;
}
int main(int argc, char **argv) {
  if (argc != 4) { fprintf(stderr, "usage: onnxfix in.onnx out.onnx opset\n"); return 2; }
  try {
    std::string in = argv[1]; g_opset = atoi(argv[3]);
    size_t sl = in.find_last_of("\\/"); g_dir = sl == std::string::npos ? "" : in.substr(0, sl + 1);
    Bytes b = readFile(in), o; int ir = 0, op = 0;
    for (auto &f : fields(b, 0, b.size())) {
      if (f.f == 1 && f.w == 0) { size_t i = f.start; varint(b, i); if (varint(b, i) != 10) throw std::runtime_error("ir"); putv(o, 1 << 3); putv(o, 9); ir++; continue; }
      if (f.f == 7 && f.w == 2) { putLen(o, 7, graph(b, f.bodyStart, f.end)); continue; }
      if (f.f == 8 && f.w == 2) {
        Bytes body; std::string dom;
        for (auto &e : fields(b, f.bodyStart, f.end)) {
          if (e.f == 1) dom.assign(b.begin() + e.bodyStart, b.begin() + e.end);
          if (e.f == 2 && e.w == 0 && (dom.empty() || dom == "ai.onnx")) { putv(body, 2 << 3); putv(body, uint64_t(g_opset)); op++; continue; }
          Bytes part = slice(b, e.start, e.end); body.insert(body.end(), part.begin(), part.end());
        }
        putLen(o, 8, body); continue;
      }
      Bytes part = slice(b, f.start, f.end); o.insert(o.end(), part.begin(), part.end());
    }
    if (ir != 1 || op != 1) throw std::runtime_error("ir/opset not found");
    std::ofstream(argv[2], std::ios::binary).write((const char *)o.data(), std::streamsize(o.size()));
    printf("%s: %d tensors inlined, %zu bytes\n", argv[2], g_inlined, o.size());
  } catch (std::exception &e) { fprintf(stderr, "onnxfix: %s\n", e.what()); return 1; }
  return 0;
}
