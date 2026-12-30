"""Build a single-file comparison page for the iceluna icon candidates."""
from pathlib import Path
import base64

here = Path(__file__).parent
base = here / 'generated-images'
out = here / 'icon-candidates.html'

items = [
    ('原版', 'original-icon-preview.png', '黑底白色等距几何折线，硬朗极简', ''),
    ('A · 月牙', 'candidate-A-crescent.png', '纯几何月牙，最克制，小尺寸最清楚', '推荐'),
    ('B · 折线', 'candidate-B-fold.png', '直线折角呼应原版骨架，偏 U 形', ''),
    ('C · 环月', 'candidate-C-ring.png', '粗环挖出月牙缺口，内缘略不规整', ''),
]

def b64(path):
    return 'data:image/png;base64,' + base64.b64encode(path.read_bytes()).decode()

cards = ''
for name, filename, desc, tag in items:
    src = b64(base / filename)
    badge = '<span class="badge">' + tag + '</span>' if tag else ''
    cards += (
        '<div class="card"><div class="head"><b>' + name + '</b>' + badge + '</div>'
        '<div class="big"><img src="' + src + '"></div>'
        '<div class="sizes"><div class="s48"><img src="' + src + '"></div>'
        '<div class="s16"><img src="' + src + '"></div></div>'
        '<div class="desc">' + desc + '</div>'
        '<div class="scale">256px / 48px / 16px</div></div>'
    )

css = """
body{margin:0;background:#0e1017;color:#e8eaf2;font-family:"Segoe UI","Microsoft YaHei UI",sans-serif;padding:32px}
h1{font-size:19px;margin:0 0 6px;font-weight:600}
.sub{color:#8d93a8;font-size:12.5px;margin-bottom:26px}
.row{display:flex;gap:18px;flex-wrap:wrap}
.card{background:#171a24;border:1px solid rgba(255,255,255,.08);border-radius:16px;padding:18px;width:230px}
.head{display:flex;align-items:center;gap:8px;font-size:14px;margin-bottom:14px}
.badge{font-size:10.5px;background:#2c3e68;color:#cfe0ff;padding:3px 8px;border-radius:20px}
.big{background:#20242f;border-radius:12px;padding:14px;display:grid;place-items:center}
.big img{width:180px;height:180px}
.sizes{display:flex;align-items:center;gap:22px;margin:16px 0 12px;padding-left:8px}
.s48 img{width:48px;height:48px}
.s16 img{width:16px;height:16px}
.desc{font-size:11.5px;color:#a7adc0;line-height:1.6;min-height:38px}
.scale{font-size:10.5px;color:#666d82;margin-top:8px}
.foot{margin-top:26px;font-size:12.5px;color:#b6c0e6;background:rgba(109,139,255,.09);
      border:1px solid rgba(109,139,255,.18);padding:14px 16px;border-radius:12px;line-height:1.7}
"""

html = (
    '<!DOCTYPE html><html lang="zh-CN"><head><meta charset="utf-8">'
    '<title>iceluna 图标候选</title><style>' + css + '</style></head><body>'
    '<h1>iceluna · 图标候选</h1>'
    '<div class="sub">延续原版黑底白色单色几何，无渐变无装饰；同时给出 48px 与 16px 的实际观感</div>'
    '<div class="row">' + cards + '</div>'
    '<div class="foot"><b>我的推荐：A</b> —— 和 iceluna 的冰月意象最直接，形状最干净，'
    '16px 任务栏里也不会糊；B 更像原版但读起来像 U 形，C 内缘有个小台阶不够利落。'
    '选定后我会把 ico 换成 16~256 九档尺寸，并把显示名一起改成 iceluna。</div>'
    '</body></html>'
)
out.write_text(html, encoding='utf-8')
print('wrote', out, out.stat().st_size, 'bytes')
