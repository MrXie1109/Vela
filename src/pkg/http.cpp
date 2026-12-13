#include "pkg/http.h"

#include <vector>

#include "net.h"
#include "value.h"

namespace vela {
namespace pkg {

bool http_get(const std::string& url, std::string* body, std::string* err) {
  std::vector<VP> args;
  args.push_back(mk_str(url));
  VP r = net_get_builtin(args);
  // net.get 的返回值是 Ok(Str) / Err(Str): Tag::Adt, s 是构造器名, items[0] 是载荷。
  if (!r || r->tag != Tag::Adt) {
    if (err) *err = "net.get returned no value";
    return false;
  }
  if (r->s == "Ok" && !r->items.empty() && r->items[0] && r->items[0]->tag == Tag::Str) {
    if (body) *body = r->items[0]->s;
    return true;
  }
  if (err) {
    *err = (r->s == "Err" && !r->items.empty() && r->items[0] && r->items[0]->tag == Tag::Str)
               ? r->items[0]->s
               : ("net.get failed with " + r->s);
  }
  return false;
}

}  // namespace pkg
}  // namespace vela
