import re, sys
# Groups prof.zsh's per-function self time into the kinds of work this review
# talks about:  ./prof.zsh -n 2000 FILE | python3 -I buckets.py
# The order matters: the first pattern that matches a function takes it.
B = [
 ("method dispatch",   r"methodCall|leanMethodCall|uninitMethodShape|invokeMethod|plainAccessor|findMethod|findAttr|MName|methodMissing|strCall"),
 ("call protocol",     r"callCallable|bindParams|evalCall|evalArgs|setupRwLinks|checkCallArity|copyOutRw|Env::|FramePool|typeCheckBind|typeMatchesArg|callPlainSub|callUser|dispatchMulti|multiCache|CallCheck|redispatch|lazyMapOver|__function"),
 ("allocator",         r"malloc|_free$|^free|xzm|bzero|operator new|operator delete|SlabPool|BodyPool|mach_absolute_time|madvise|_os_unfair|nanov2|szone"),
 ("regex engine",      r"Regex|RxMatch|MState|Ltm|Grammar|regexMatch|substSelect|classMatch"),
 ("hash tables",       r"ValueHash|ChunkList|hashSubKey|StrMap|unordered_map|__hash_table|murmur|cityhash"),
 ("numbers",           r"applyArith|BigInt|intOp|isSetOpStr|numify|RatNum|Rat|strtod|to_chars|fmt|dtoa|pow"),
 ("strings and bytes", r"memcmp|memmove|memcpy|strlen|basic_string|CowStr|IStr|string_view|utf8|grapheme|Unicode|toStr|strcmp|memchr"),
 ("value traffic",     r"Value::Value|Value::operator=|Value::~Value|RVec|ValueVec|destroyAll|growAndBuild|shared_ptr|__shared|release|retain|Value::copy|Value::"),
 ("tree walk",         r"Interpreter::eval|Interpreter::exec|runLoopBody|lvalue|boolify|binaryFastHandler|tlv_get_addr|chkstk|assignListTarget|runAttrDefaults|Interpreter::"),
 ("not symbolized",    r"^\?\?\?"),
]
tot = {}; n = 0; rest = []
for ln in sys.stdin:
    m = re.match(r"\s*([\d.]+)%\s+(\d+)\s+(.*)", ln)
    if not m: continue
    c = int(m.group(2)); f = m.group(3); n += c
    for name, rx in B:
        if re.search(rx, f): tot[name] = tot.get(name, 0) + c; break
    else:
        tot["other"] = tot.get("other", 0) + c; rest.append((c, f))
for name, c in sorted(tot.items(), key=lambda kv: -kv[1]):
    print(f"{100.0*c/n:5.1f}%  {name}")
if "-v" in sys.argv:
    for c, f in sorted(rest, reverse=True)[:15]: print(f"      other: {100.0*c/n:4.1f}%  {f[:90]}")
