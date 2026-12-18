// A build without an embedded net (the website's ply.wasm): NNUE::embedded()
// is nullptr and the Eval option stays classic. See net_embedded.cpp.in.
#include <cstddef>

namespace NNUE::Data {
extern const unsigned char kNet[] = {0};
extern const size_t kNetSize = 0;
extern const char kNetName[] = "";
}  // namespace NNUE::Data
