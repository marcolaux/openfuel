#!/usr/bin/env python3
"""check_docs.py - the documentation and website point at nothing that is not there. Run by tools/run_host_tests.sh.

    python3 tools/check_docs.py [TREE]

Every relative link and picture in README.md, docs/**/*.md and site/*.html exists, site/ matches site/posts.md, and
every tool that README.md and docs/INSTALL.md name (tools/..., build.sh) exists.
"""
import os
import re
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_site  # noqa: E402

LINK = re.compile(r'!?\[[^\]]*\]\(\s*<?([^)\s>]+)>?(?:\s+"[^"]*")?\s*\)|<(?:img|a)\s[^>]*?(?:src|href)="([^"]+)"')
TOOL = re.compile(r'(?<![\w/.-])(?:\./)?(tools/[\w.-]+\.(?:py|sh|cpp)|build\.sh)\b')
NAMING_TOOLS = ('README.md', os.path.join('docs', 'INSTALL.md'))


def problems(root):
    pages = [os.path.join(root, 'README.md')]
    for folder, _, names in os.walk(os.path.join(root, 'docs')):
        pages += [os.path.join(folder, n) for n in names if n.endswith('.md')]
    found = []
    for page in sorted(pages):
        name = os.path.relpath(page, root)
        with open(page, encoding='utf-8') as f:
            text = f.read()
        prose = re.sub(r'^```.*?^```', '', text, flags=re.M | re.S)  # what code blocks hold are not links
        for match in LINK.finditer(re.sub(r'`[^`\n]*`', '', prose)):
            target = (match[1] or match[2]).split('#')[0]
            if not target or re.match(r'[a-z][a-z0-9+.-]*:', target, re.I):
                continue
            if not os.path.exists(os.path.normpath(os.path.join(os.path.dirname(page), target))):
                found.append('%s: link to %s, which is not there' % (name, target))
        if name in NAMING_TOOLS:
            for tool in sorted(set(TOOL.findall(text))):
                if not os.path.isfile(os.path.join(root, tool)):
                    found.append('%s: names %s, which is not there' % (name, tool))
    found.extend(build_site.problems(root))
    return found


if __name__ == '__main__':
    bad = problems(sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    print('\n'.join(bad) if bad else 'check_docs: ok')
    sys.exit(1 if bad else 0)
