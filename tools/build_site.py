#!/usr/bin/env python3
"""build_site.py - keep the project website's history log, home preview and Atom feed in sync with site/posts.md,
check every link and image in site/, or export a standalone folder for static hosting.

    python3 tools/build_site.py                 update site/index.html, site/history.html and site/feed.xml
    python3 tools/build_site.py --check         exit 1 if generated blocks are stale or any site link is broken
    python3 tools/build_site.py --out DIR       export a self-contained web root (copies needed docs/images/*.jpg)
"""
import argparse
import html
import os
import re
import shutil
import sys

sys.dont_write_bytecode = True
TOOLS = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(TOOLS)

HEADER_RE = re.compile(r'^##\s+(\d{4}-\d{2}-\d{2})\s*\|\s*([^|\n]+?)\s*\|\s*(.+?)\s*$')
ID_RE = re.compile(r'^<!--\s*id:\s*([a-z0-9][a-z0-9-]*)\s*-->$')
IMAGE_RE = re.compile(r'^!\[([^\]]*)\]\(([^)\s]+)\)\s*$')
INLINE_CODE_RE = re.compile(r'`([^`\n]+)`')
BOLD_RE = re.compile(r'\*\*([^*]+)\*\*')
ITALIC_RE = re.compile(r'(?<!\*)\*([^*\n]+)\*(?!\*)')
MD_LINK_RE = re.compile(r'\[([^\]]+)\]\(([^)\s]+)\)')
HTML_ATTR_RE = re.compile(r'<(?:a|img|link|script|source|video)\b[^>]*?\b(?:href|src|poster)="([^"]+)"')
HTML_ID_RE = re.compile(r'\bid="([^"]+)"')

MONTHS = ('', 'January', 'February', 'March', 'April', 'May', 'June',
          'July', 'August', 'September', 'October', 'November', 'December')
SHORT_MONTHS = ('', 'Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun',
                'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec')


def human_date(iso_date, short=False):
    y, m, d = (int(part) for part in iso_date.split('-'))
    names = SHORT_MONTHS if short else MONTHS
    return '%d %s %d' % (d, names[m], y)


def slugify(text):
    slug = re.sub(r'[^a-z0-9]+', '-', text.lower()).strip('-')
    return slug or 'entry'


def render_inline(text):
    """Convert basic inline Markdown (`code`, **bold**, *italic*, [text](url)) safely to HTML."""
    tokens = []

    def stash(fragment):
        key = '\x00%d\x00' % len(tokens)
        tokens.append(fragment)
        return key

    text = INLINE_CODE_RE.sub(lambda m: stash('<code>%s</code>' % html.escape(m.group(1))), text)
    text = MD_LINK_RE.sub(
        lambda m: stash('<a href="%s">%s</a>' % (html.escape(m.group(2), quote=True), html.escape(m.group(1)))),
        text,
    )
    escaped = html.escape(text)
    escaped = BOLD_RE.sub(r'<strong>\1</strong>', escaped)
    escaped = ITALIC_RE.sub(r'<em>\1</em>', escaped)
    for idx, fragment in enumerate(tokens):
        escaped = escaped.replace('\x00%d\x00' % idx, fragment)
    return escaped


def render_body(lines):
    """Render paragraphs, bullet lists and single-line images inside a post body."""
    blocks = []
    para = []
    items = []

    def flush_para():
        if para:
            blocks.append('<p>%s</p>' % render_inline(' '.join(para)))
            para.clear()

    def flush_list():
        if items:
            lis = ''.join('<li>%s</li>' % render_inline(item) for item in items)
            blocks.append('<ul>%s</ul>' % lis)
            items.clear()

    for raw in lines:
        stripped = raw.strip()
        if not stripped:
            flush_para()
            flush_list()
            continue
        img = IMAGE_RE.match(stripped)
        if img:
            flush_para()
            flush_list()
            alt, src = img.group(1), img.group(2)
            blocks.append(
                '<figure class="entry-figure">'
                '<img src="%s" alt="%s" loading="lazy" data-lightbox>'
                '<figcaption>%s</figcaption>'
                '</figure>' % (html.escape(src, quote=True), html.escape(alt, quote=True), html.escape(alt))
            )
            continue
        if stripped.startswith('- '):
            flush_para()
            items.append(stripped[2:].strip())
            continue
        flush_list()
        para.append(stripped)

    flush_para()
    flush_list()
    return '\n            '.join(blocks)


def plain_excerpt(lines, limit=220):
    words = []
    for raw in lines:
        stripped = raw.strip()
        if not stripped or IMAGE_RE.match(stripped) or stripped.startswith('<!--'):
            continue
        if stripped.startswith('- '):
            stripped = stripped[2:].strip()
        cleaned = INLINE_CODE_RE.sub(r'\1', stripped)
        cleaned = MD_LINK_RE.sub(r'\1', cleaned)
        cleaned = cleaned.replace('**', '').replace('*', '')
        words.append(cleaned)
    joined = ' '.join(words)
    if len(joined) <= limit:
        return joined
    cut = joined[:limit].rsplit(' ', 1)[0]
    return cut.rstrip('.,;:') + '...'


def parse_posts(posts_path):
    with open(posts_path, encoding='utf-8') as f:
        lines = f.read().splitlines()

    posts = []
    current = None
    seen_ids = set()
    in_comment = False

    for lineno, line in enumerate(lines, 1):
        stripped = line.strip()
        if in_comment:
            if '-->' in stripped:
                in_comment = False
            continue
        if stripped.startswith('<!--') and not ID_RE.match(stripped):
            if '-->' not in stripped:
                in_comment = True
            continue
        header = HEADER_RE.match(line)
        if header:
            if current:
                posts.append(current)
            date_str, category, title = header.group(1), header.group(2).strip(), header.group(3).strip()
            current = {
                'date': date_str,
                'category': category,
                'category_slug': slugify(category),
                'title': title,
                'id': '%s-%s' % (date_str, slugify(title)),
                'lines': [],
                'lineno': lineno,
            }
            continue
        if current is None:
            continue
        id_match = ID_RE.match(stripped)
        if id_match and not current['lines']:
            current['id'] = id_match.group(1)
            continue
        current['lines'].append(line)

    if current:
        posts.append(current)

    if not posts:
        raise ValueError('%s: no history entries found' % posts_path)

    for post in posts:
        if post['id'] in seen_ids:
            raise ValueError('%s:%d: duplicate entry id %s' % (posts_path, post['lineno'], post['id']))
        seen_ids.add(post['id'])
        post['html'] = render_body(post['lines'])
        post['excerpt'] = plain_excerpt(post['lines'])
        if not post['html']:
            raise ValueError('%s:%d: entry %s has no body text' % (posts_path, post['lineno'], post['id']))

    return posts


def render_history_filters(posts):
    counts = {}
    order = []
    for p in posts:
        slug = p['category_slug']
        if slug not in counts:
            counts[slug] = {'label': p['category'], 'count': 0}
            order.append(slug)
        counts[slug]['count'] += 1

    buttons = [
        '<button type="button" class="filter-chip is-active" data-filter="all" aria-pressed="true">'
        'All entries <span class="chip-count">%d</span></button>' % len(posts)
    ]
    for slug in order:
        info = counts[slug]
        buttons.append(
            '<button type="button" class="filter-chip" data-filter="%s" aria-pressed="false">'
            '%s <span class="chip-count">%d</span></button>'
            % (html.escape(slug, quote=True), html.escape(info['label']), info['count'])
        )
    return '\n          '.join(buttons)


def render_history_entries(posts):
    articles = []
    for idx, p in enumerate(posts):
        eid = html.escape(p['id'], quote=True)
        cslug = html.escape(p['category_slug'], quote=True)
        lead_cls = ' is-latest' if idx == 0 else ''
        latest_pill = '<span class="devlog-latest-pill">Latest</span>' if idx == 0 else ''
        articles.append(
            '<article class="log-entry devlog-entry%s" id="%s" data-category="%s">\n'
            '          <div class="devlog-rail" aria-hidden="true">\n'
            '            <span class="devlog-dot"></span>\n'
            '          </div>\n'
            '          <div class="card devlog-card">\n'
            '            <header class="devlog-card-head">\n'
            '              <div class="devlog-card-meta">\n'
            '                <time datetime="%s">%s</time>\n'
            '                <span class="devlog-topic">%s</span>\n'
            '                %s\n'
            '              </div>\n'
            '              <a class="log-anchor" href="#%s" aria-label="Permalink to %s">#</a>\n'
            '            </header>\n'
            '            <div class="log-content">\n'
            '              <h2><a href="#%s">%s</a></h2>\n'
            '              %s\n'
            '            </div>\n'
            '          </div>\n'
            '        </article>'
            % (
                lead_cls,
                eid,
                cslug,
                html.escape(p['date'], quote=True),
                html.escape(human_date(p['date'])),
                html.escape(p['category']),
                latest_pill,
                eid,
                html.escape(p['title'], quote=True),
                eid,
                html.escape(p['title']),
                p['html'],
            )
        )
    return '\n\n        '.join(articles)


def render_latest_cards(posts, count=4):
    chosen = posts[:count]
    if not chosen:
        return ''
    lead = chosen[0]
    lead_id = html.escape(lead['id'], quote=True)
    lead_excerpt = html.escape(plain_excerpt(lead['lines'], limit=340))
    lead_html = (
        '<article class="card devlog-lead-card">\n'
        '            <div class="devlog-card-meta">\n'
        '              <span class="devlog-latest-pill">Latest dispatch</span>\n'
        '              <time datetime="%s">%s</time>\n'
        '              <span class="devlog-topic">%s</span>\n'
        '            </div>\n'
        '            <h3><a href="history.html#%s">%s</a></h3>\n'
        '            <p>%s</p>\n'
        '            <a class="more" href="history.html#%s">Read full entry in the Devlog</a>\n'
        '          </article>'
        % (
            html.escape(lead['date'], quote=True),
            html.escape(human_date(lead['date'])),
            html.escape(lead['category']),
            lead_id,
            html.escape(lead['title']),
            lead_excerpt,
            lead_id,
        )
    )
    rest_cards = []
    for p in chosen[1:]:
        eid = html.escape(p['id'], quote=True)
        rest_cards.append(
            '<a class="card devlog-mini-card" href="history.html#%s">\n'
            '              <div class="devlog-card-meta">\n'
            '                <time datetime="%s">%s</time>\n'
            '                <span class="devlog-topic">%s</span>\n'
            '              </div>\n'
            '              <h3>%s</h3>\n'
            '              <p>%s</p>\n'
            '            </a>'
            % (
                eid,
                html.escape(p['date'], quote=True),
                html.escape(human_date(p['date'], short=True)),
                html.escape(p['category']),
                html.escape(p['title']),
                html.escape(plain_excerpt(p['lines'], limit=145)),
            )
        )
    side_html = (
        '<div class="devlog-side-stack">\n            '
        + '\n            '.join(rest_cards)
        + '\n          </div>'
    )
    return lead_html + '\n          ' + side_html


def render_feed(posts):
    updated = posts[0]['date'] + 'T12:00:00Z'
    entries = []
    for idx, p in enumerate(posts):
        eid = html.escape(p['id'])
        # Keep deterministic per-entry timestamps ordered within the same date
        hour = max(0, 23 - (idx % 24))
        stamp = '%sT%02d:00:00Z' % (p['date'], hour)
        entries.append(
            '  <entry>\n'
            '    <id>urn:openfuel:history:%s</id>\n'
            '    <title>%s</title>\n'
            '    <updated>%s</updated>\n'
            '    <category term="%s"/>\n'
            '    <link href="history.html#%s" rel="alternate"/>\n'
            '    <summary>%s</summary>\n'
            '    <content type="html">%s</content>\n'
            '  </entry>'
            % (
                eid,
                html.escape(p['title']),
                stamp,
                html.escape(p['category'], quote=True),
                html.escape(p['id'], quote=True),
                html.escape(p['excerpt']),
                html.escape(p['html']),
            )
        )
    return (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<feed xmlns="http://www.w3.org/2005/Atom">\n'
        '  <id>urn:openfuel:history</id>\n'
        '  <title>OpenFUEL — History &amp; Devlog</title>\n'
        '  <subtitle>Progress, hardware measurements and release notes for OpenFUEL, the open-source reimplementation of FUEL (2009).</subtitle>\n'
        '  <updated>%s</updated>\n'
        '  <link href="history.html" rel="alternate"/>\n'
        '  <link href="feed.xml" rel="self"/>\n'
        '  <author>\n'
        '    <name>OpenFUEL contributors</name>\n'
        '  </author>\n'
        '%s\n'
        '</feed>\n' % (updated, '\n'.join(entries))
    )


def replace_block(text, marker, content, indent=''):
    pattern = re.compile(
        r'(<!-- BEGIN %s -->\n)(?:.*?\n)?([ \t]*<!-- END %s -->)' % (re.escape(marker), re.escape(marker)),
        re.S,
    )
    if not pattern.search(text):
        raise ValueError('missing marker block %s' % marker)
    return pattern.sub(lambda m: m.group(1) + indent + content + '\n' + m.group(2), text, count=1)


def expected_files(root):
    site_dir = os.path.join(root, 'site')
    posts_path = os.path.join(site_dir, 'posts.md')
    posts = parse_posts(posts_path)

    index_path = os.path.join(site_dir, 'index.html')
    history_path = os.path.join(site_dir, 'history.html')
    feed_path = os.path.join(site_dir, 'feed.xml')

    with open(index_path, encoding='utf-8') as f:
        index_html = f.read()
    index_html = replace_block(index_html, 'LATEST_POSTS', render_latest_cards(posts, 4), indent='          ')
    index_html = replace_block(
        index_html,
        'POST_META',
        'Updated <time datetime="%s">%s</time> &middot; %d logged %s'
        % (
            html.escape(posts[0]['date'], quote=True),
            html.escape(human_date(posts[0]['date'])),
            len(posts),
            'entry' if len(posts) == 1 else 'entries',
        ),
        indent='            ',
    )

    with open(history_path, encoding='utf-8') as f:
        history_html = f.read()
    history_html = replace_block(history_html, 'HISTORY_FILTERS', render_history_filters(posts), indent='          ')
    history_html = replace_block(history_html, 'HISTORY_POSTS', render_history_entries(posts), indent='        ')
    history_html = replace_block(
        history_html,
        'HISTORY_SUMMARY',
        'Latest entry: <time datetime="%s">%s</time> &middot; %d %s recorded'
        % (
            html.escape(posts[0]['date'], quote=True),
            html.escape(human_date(posts[0]['date'])),
            len(posts),
            'entry' if len(posts) == 1 else 'entries',
        ),
        indent='          ',
    )

    return {
        index_path: index_html,
        history_path: history_html,
        feed_path: render_feed(posts),
    }


def link_problems(site_dir, root_label=None):
    found = []
    html_files = sorted(
        os.path.join(site_dir, n) for n in os.listdir(site_dir) if n.endswith('.html')
    )
    ids_by_file = {}
    for page in html_files:
        with open(page, encoding='utf-8') as f:
            ids_by_file[os.path.normpath(page)] = set(HTML_ID_RE.findall(f.read()))

    base = root_label or os.path.dirname(site_dir)
    for page in html_files:
        rel_name = os.path.relpath(page, base)
        with open(page, encoding='utf-8') as f:
            text = f.read()
        for match in HTML_ATTR_RE.finditer(text):
            raw_target = html.unescape(match.group(1)).strip()
            if not raw_target or re.match(r'[a-z][a-z0-9+.-]*:', raw_target, re.I):
                continue
            path_part, _, frag = raw_target.partition('#')
            target_file = page if not path_part else os.path.normpath(os.path.join(os.path.dirname(page), path_part))
            if not os.path.exists(target_file):
                found.append('%s: link to %s, which is not there' % (rel_name, raw_target))
                continue
            if frag and target_file in ids_by_file and frag not in ids_by_file[target_file]:
                found.append('%s: anchor #%s missing in %s' % (rel_name, frag, os.path.basename(target_file)))
    return found


def problems(root):
    site_dir = os.path.join(root, 'site')
    if not os.path.isdir(site_dir):
        return []
    found = []
    try:
        expected = expected_files(root)
    except (OSError, ValueError) as exc:
        return ['site: %s' % exc]

    for path, content in expected.items():
        rel = os.path.relpath(path, root)
        if not os.path.isfile(path):
            found.append('%s: missing (run python3 tools/build_site.py)' % rel)
            continue
        with open(path, encoding='utf-8') as f:
            actual = f.read()
        if actual != content:
            found.append('%s: out of date with site/posts.md (run python3 tools/build_site.py)' % rel)

    found.extend(link_problems(site_dir, root_label=root))
    return found


def build(root):
    expected = expected_files(root)
    for path, content in expected.items():
        with open(path, 'w', encoding='utf-8') as f:
            f.write(content)
    bad = link_problems(os.path.join(root, 'site'), root_label=root)
    if bad:
        raise ValueError('\n'.join(bad))


def export_dist(root, out_dir):
    build(root)
    site_dir = os.path.join(root, 'site')
    out_real = os.path.realpath(os.path.expanduser(out_dir))
    repo_real = os.path.realpath(root)
    if (out_real + os.sep).startswith(repo_real + os.sep):
        raise ValueError('--out must not be inside the repository')
    if os.path.exists(out_real) and os.listdir(out_real):
        raise ValueError('%s is not empty' % out_real)

    os.makedirs(os.path.join(out_real, 'images'), exist_ok=True)
    with open(os.path.join(out_real, '.nojekyll'), 'w', encoding='utf-8'):
        pass
    needed_images = set()

    for name in sorted(os.listdir(site_dir)):
        if name == 'posts.md' or name.startswith('.'):
            continue
        src = os.path.join(site_dir, name)
        if os.path.isdir(src) and name in ('fonts', 'scenes'):
            shutil.copytree(src, os.path.join(out_real, name))
        if not os.path.isfile(src):
            continue
        dst = os.path.join(out_real, name)
        if name.endswith(('.html', '.xml', '.css')):
            with open(src, encoding='utf-8') as f:
                text = f.read()
            for img_match in re.finditer(r'\.\./docs/images/([A-Za-z0-9._-]+\.(?:jpg|jpeg|png))', text):
                needed_images.add(img_match.group(1))
            rewritten = text.replace('../docs/images/', 'images/')
            # Standalone web root does not carry ../docs/*.md; link repo docs overview gracefully if any
            with open(dst, 'w', encoding='utf-8') as f:
                f.write(rewritten)
        else:
            shutil.copyfile(src, dst)

    for img_name in sorted(needed_images):
        src_img = os.path.join(root, 'docs', 'images', img_name)
        if not os.path.isfile(src_img):
            raise ValueError('referenced image missing: %s' % src_img)
        shutil.copyfile(src_img, os.path.join(out_real, 'images', img_name))

    bad = link_problems(out_real, root_label=out_real)
    if bad:
        raise ValueError('\n'.join(bad))
    return len(needed_images)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--check', action='store_true', help='verify generated blocks and links without writing')
    ap.add_argument('--out', help='export a standalone static web root to an empty folder outside the repo')
    ap.add_argument('--root', default=REPO, help=argparse.SUPPRESS)
    args = ap.parse_args()

    if args.check:
        bad = problems(args.root)
        if bad:
            print('\n'.join(bad), file=sys.stderr)
            return 1
        print('build_site: ok')
        return 0

    try:
        if args.out:
            copied = export_dist(args.root, args.out)
            print('build_site: exported standalone site to %s (%d images)' % (args.out, copied))
        else:
            build(args.root)
            print('build_site: updated site/index.html, site/history.html, site/feed.xml')
    except (OSError, ValueError) as exc:
        print('build_site: %s' % exc, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
