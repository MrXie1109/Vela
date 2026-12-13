/**
 * \file runtime/pattern.cpp
 */

#include "pattern.h"

#include "runtime.h"

bool match_pattern(const Pattern& p, const VP& v, EnvP& env) {
  switch (p.k) {
    case Pattern::K::Wild:
      return true;

    case Pattern::K::Var:
      env = env_extend(env, p.name, v);
      return true;

    case Pattern::K::Lit:
      return equal(p.lit, v);

    case Pattern::K::Ctor: {
      if (!v || v->tag != Tag::Adt) return false;
      if (v->s != p.name) return false;
      if (v->items.size() != p.subs.size()) return false;
      for (size_t k = 0; k < p.subs.size(); ++k)
        if (!match_pattern(p.subs[k], v->items[k], env)) return false;
      return true;
    }

    case Pattern::K::Tuple: {
      if (!v || v->tag != Tag::Tuple) return false;
      if (v->items.size() != p.subs.size()) return false;
      for (size_t k = 0; k < p.subs.size(); ++k)
        if (!match_pattern(p.subs[k], v->items[k], env)) return false;
      return true;
    }

    case Pattern::K::Record: {
      if (!v || v->tag != Tag::Record) return false;
      for (auto& f : p.fields) {
        VP got = field_of(v, f.first);
        if (!got) return false;
        if (!match_pattern(f.second, got, env)) return false;
      }
      return true;
    }

    case Pattern::K::List: {
      if (!v || v->tag != Tag::List) return false;
      if (v->items.size() != p.subs.size()) return false;
      for (size_t k = 0; k < p.subs.size(); ++k)
        if (!match_pattern(p.subs[k], v->items[k], env)) return false;
      return true;
    }

    case Pattern::K::Cons: {
      if (!v || v->tag != Tag::List || v->items.empty()) return false;
      if (!match_pattern(p.subs[0], v->items[0], env)) return false;
      std::vector<VP> rest(v->items.begin() + 1, v->items.end());
      if (!p.tail) return rest.empty();
      return match_pattern(*p.tail, mk_list(std::move(rest)), env);
    }
  }
  return false;
}
