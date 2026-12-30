#!/usr/bin/env python3
"""Who holds the C heap: reads heapsites_<n>.txt of a build with -DFUELGX_HEAP_SITES=ON (src/heap_sites.cpp).

    tools/heap_sites.py ELF DUMP [DUMP2]     the largest owners; with DUMP2 also what grew between the two
    --top N      lines (25)     --depth N    calls per owner (3)     --peak    the owners at the highest heap
"""
import argparse, bisect, collections, os, re, shutil, subprocess

SKIP = re.compile(r"^(__wrap_|__real_|operator new|std::|void std::|__gnu_cxx|.*_M_|malloc|calloc|realloc|\(anonymous namespace\)::(Add|OnFrame)|_Unwind|__gnu_Unwind)")


def tool(name):
    return shutil.which(name) or os.path.join(os.environ.get("VITASDK", os.path.expanduser("~/projects/vitasdk")), "bin", name)


class Names:
    def __init__(self, elf):
        out = subprocess.run([tool("arm-vita-eabi-nm"), "-nC", elf], capture_output=True, text=True, check=True).stdout
        rows = [l.split(" ", 2) for l in out.splitlines() if re.match(r"^[0-9a-f]+ [tTwW] ", l)]
        self.at = [int(r[0], 16) & ~1 for r in rows]
        self.name = [re.sub(r"\[clone [^]]*\]", "", r[2]).strip() for r in rows]
        self.shift = 0
        self.anchor = next(int(r[0], 16) & ~1 for r in rows if "DumpHeapSites" in r[2])

    def of(self, pc):
        i = bisect.bisect_right(self.at, (pc & ~1) - self.shift - 1) - 1
        return self.name[i] if i >= 0 else hex(pc)


class Dump:
    def __init__(self, path, names):
        self.sites, self.blocks, self.free = {}, [], []
        for line in open(path):
            w = line.split()
            if w[0] == "when":
                self.when = " ".join(w[1:])
            elif w[0] == "arena":
                self.arena, self.high, self.tracked = int(w[1]), int(w[3]), int(w[5])
            elif w[0] == "anchor":
                names.shift = (int(w[1], 16) & ~1) - names.anchor
            elif w[0] == "site":
                self.sites[int(w[1])] = (int(w[2]), int(w[3]), int(w[4]), [int(x, 16) for x in w[5:]])
            elif w[0] == "block":
                self.blocks.append((int(w[1], 16), int(w[2]), int(w[3])))
            elif w[0] == "free":
                self.free.append((int(w[1], 16), int(w[2])))
        self.blocks.sort()

    def owners(self, names, depth, column):
        sums = collections.Counter()
        for site in self.sites.values():
            calls = [names.of(pc) for pc in site[3]]
            calls = [re.sub(r"\(.*", "", c.replace("(anonymous namespace)::", "")) for c in calls if not SKIP.match(c)]
            sums[" < ".join(calls[:depth])] += site[column]
        return sums


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("elf"), p.add_argument("dump"), p.add_argument("second", nargs="?")
    p.add_argument("--top", type=int, default=25), p.add_argument("--depth", type=int, default=3)
    p.add_argument("--peak", action="store_true")
    a = p.parse_args()
    names = Names(a.elf)
    first = Dump(a.dump, names)
    column = 2 if a.peak else 0
    old = first.owners(names, a.depth, column)
    for d in filter(None, [first, Dump(a.second, names) if a.second else None]):
        sizes = sorted((s for _, s in d.free), reverse=True)
        print(f"{d.when}: arena {d.arena >> 10} highest {d.high >> 10} tracked {d.tracked >> 10} KiB; free {sum(sizes) >> 10} KiB in "
              f"{len(sizes)} pieces, largest {[s >> 10 for s in sizes[:8]]}")
        last = d
    new = last.owners(names, a.depth, column)
    if a.second:
        for name, size in sorted(((n, new[n] - old[n]) for n in set(new) | set(old)), key=lambda x: -abs(x[1]))[: a.top]:
            print(f"{size / 1024:+9.0f} KiB  {name}")
        print()
    for name, size in new.most_common(a.top):
        print(f"{size / 1024:9.0f} KiB  {name}")


main()
