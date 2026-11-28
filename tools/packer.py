"""Skyline bottom-left rectangle packer for texture atlas pages.

Pages are square-ish power-of-two textures (max 1024 on PICA200). Items are
packed in descending height order; each page keeps a skyline of segments.
"""


class Page:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.skyline = [(0, 0, w)]  # (x, y, width) segments
        self.used_h = 0
        self.area = 0

    def _fit(self, i, w, h):
        """y at which a w×h rect fits starting at segment i, or None."""
        x = self.skyline[i][0]
        if x + w > self.w:
            return None
        y, remaining, j = 0, w, i
        while remaining > 0:
            if j >= len(self.skyline):
                return None
            y = max(y, self.skyline[j][1])
            if y + h > self.h:
                return None
            remaining -= self.skyline[j][2]
            j += 1
        return y

    def insert(self, w, h):
        best = None
        for i in range(len(self.skyline)):
            y = self._fit(i, w, h)
            if y is None:
                continue
            key = (y + h, self.skyline[i][2])
            if best is None or key < best[0]:
                best = (key, i, self.skyline[i][0], y)
        if best is None:
            return None
        _, i, x, y = best
        self._add_segment(i, x, y + h, w)
        self.used_h = max(self.used_h, y + h)
        self.area += w * h
        return x, y

    def _add_segment(self, i, x, y, w):
        self.skyline.insert(i, (x, y, w))
        j = i + 1
        while j < len(self.skyline):
            sx, sy, sw = self.skyline[j]
            px, _, pw = self.skyline[j - 1]
            if sx < px + pw:
                shrink = px + pw - sx
                if sw - shrink <= 0:
                    self.skyline.pop(j)
                    continue
                self.skyline[j] = (sx + shrink, sy, sw - shrink)
            break
        # merge equal-height neighbours
        k = 0
        while k < len(self.skyline) - 1:
            ax, ay, aw = self.skyline[k]
            bx, by, bw = self.skyline[k + 1]
            if ay == by:
                self.skyline[k] = (ax, ay, aw + bw)
                self.skyline.pop(k + 1)
            else:
                k += 1


def pot(n):
    p = 8
    while p < n:
        p *= 2
    return p


class Packer:
    """Incremental packer: each add() call sorts its own items by height but
    reuses pages from earlier calls, so items added together tend to share pages."""

    def __init__(self, page_w=1024, page_h=1024, pad=1):
        self.page_w, self.page_h, self.pad = page_w, page_h, pad
        self.pages, self.placements = [], {}

    def add(self, items, first_page=0):
        """Place items, trying pages from first_page onward before opening new ones."""
        for key, w, h in sorted(items, key=lambda it: (-it[2], -it[1])):
            if w == 0 or h == 0:
                continue
            pw, ph = min(w + self.pad, self.page_w), min(h + self.pad, self.page_h)
            if w > self.page_w or h > self.page_h:
                raise ValueError(f"{key}: {w}x{h} does not fit a page")
            for pi in range(first_page, len(self.pages)):
                pos = self.pages[pi].insert(pw, ph)
                if pos:
                    self.placements[key] = (pi, pos[0], pos[1])
                    break
            else:
                self.pages.append(Page(self.page_w, self.page_h))
                pos = self.pages[-1].insert(pw, ph)
                self.placements[key] = (len(self.pages) - 1, pos[0], pos[1])

    def sizes(self):
        sizes = [(p.w, pot(p.used_h)) for p in self.pages]
        fill = [p.area / (w * h) for p, (w, h) in zip(self.pages, sizes)]
        return sizes, fill


def pack(items, page_w=1024, page_h=1024, pad=1):
    """items: list of (key, w, h). Returns (placements, pages).

    placements: key -> (page_index, x, y). pages: list of (w, h) trimmed to
    the smallest power-of-two height that holds the content."""
    order = sorted(items, key=lambda it: (-it[2], -it[1]))
    pages, placements = [], {}
    for key, w, h in order:
        if w == 0 or h == 0:
            continue
        # Padding is a gutter against neighbours; it can be dropped at the page edge.
        pw, ph = min(w + pad, page_w), min(h + pad, page_h)
        if pw > page_w or ph > page_h:
            raise ValueError(f"{key}: {w}x{h} does not fit a {page_w}x{page_h} page")
        for pi, page in enumerate(pages):
            pos = page.insert(pw, ph)
            if pos:
                placements[key] = (pi, pos[0], pos[1])
                break
        else:
            page = Page(page_w, page_h)
            pages.append(page)
            pos = page.insert(pw, ph)
            placements[key] = (len(pages) - 1, pos[0], pos[1])
    sizes = [(p.w, pot(p.used_h)) for p in pages]
    fill = [p.area / (w * h) for p, (w, h) in zip(pages, sizes)]
    return placements, sizes, fill
