"""Summarise gdb_origin2.py output (ORIGIN <phase> <count> <stack>) into the
addendum §1.1 categories, per measured commit."""
import re, sys
CATS = [
    ("captured-variable environment (MAKE_CAPTURED)", r"^ProtoObject::newChild <- protoST::ExecutionEngine::runLoop"),
    ("MAKE_ARRAY (literal #() and brace {})", r"makeArrayInstance.*<- protoST::ExecutionEngine::runLoop$"),
    ("instance (basicNew/new from template)", r"^ProtoObject::newClone"),
    ("asArray result", r"prim_Collection_asArray"),
    ("Association", r"makeAssociation"),
    ("OrderedCollection new", r"prim_OC_classNew"),
    ("copy/shallowCopy", r"shallowCopy"),
    ("collect:/select:/reject:/, result", r"makeInstanceOfSpecies"),
    ("String split to Array", r"splitToArray"),
    ("Dictionary/Set new", r"makeSetInstance|makeDictInstance|prim_Dict_classNew|prim_Set_classNew"),
    ("Array other (new:, with:, primitives)", r"makeArrayInstance"),
    ("Interval", r"makeIntervalInstance"),
]
def summarise(path, commits):
    tot, cats, phases = 0, {}, {}
    for line in open(path):
        m = re.match(r"ORIGIN (\S+) (\d+) (.*)$", line.rstrip("\n"))
        if not m: continue
        ph, n, stack = m.group(1), int(m.group(2)), m.group(3)
        tot += n; phases[ph] = phases.get(ph, 0) + n
        name = next((c for c, rx in CATS if re.search(rx, stack)), "other: " + stack[:110])
        cats[name] = cats.get(name, 0) + n
    return tot / commits, {k: v / commits for k, v in cats.items()}, {k: v / commits for k, v in phases.items()}
commits = int(sys.argv[1])
for path in sys.argv[2:]:
    tot, cats, phases = summarise(path, commits)
    print(f"{path}: per commit ({commits} measured), total {tot:g}")
    for k, v in sorted(cats.items(), key=lambda kv: -kv[1]):
        print(f"  {v:8g}  {100*v/tot:5.1f}%  {k}")
    print("  phases:", {k: phases[k] for k in sorted(phases)})
