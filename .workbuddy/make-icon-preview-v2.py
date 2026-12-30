"""Single-file comparison page for the second icon pass."""
from pathlib import Path
import base64

here = Path(__file__).parent
base = here / 'generated-images'
out = here / 'icon-candidates-v2.html'

items = [
    ('原版', 'original-icon-preview.png', '黑底白色等距几何折线，硬朗极简', ''),
    ('A · 灵动胶囊', 'v2-A-capsule.png', '描边胶囊 + 状态点与短条，灵动岛的直接抽象', ''),
    ('B · 岛与 Dock', 'v2-B-island-dock.png', '上方短胶囊 + 下方长条与图标位，产品形态最直白', ''),
    ('C · 叠层玻璃', 'v2-C-layers.png', '错位叠放的玻璃面板，对应液态玻璃与桌面组件', '推荐'),
    ('D · 折角', 'v2-D-fold.png', '直角折臂 + 小方块，呼应原版的硬朗几何', ''),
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
.row{display:flex;gap:16px;flex-wrap:wrap}
.card{background:#171a24;border:1px solid rgba(255,255,255,.08);border-radius:16px;padding:16px;width:216px}
.head{display:flex;align-items:center;gap:8px;font-size:13.5px;margin-bottom:12px}
.badge{font-size:10.5px;background:#2c3e68;color:#cfe0ff;padding:3px 8px;border-radius:20px}
.big{background:#20242f;border-radius:12px;padding:12px;display:grid;place-items:center}
.big img{width:172px;height:172px}
.sizes{display:flex;align-items:center;gap:22px;margin:14px 0 10px;padding-left:8px}
.s48 img{width:48px;height:48px}
.s16 img{width:16px;height:16px}
.desc{font-size:11.5px;color:#a7adc0;line-height:1.6;min-height:56px}
.scale{font-size:10.5px;color:#666d82;margin-top:8px}
.foot{margin-top:26px;font-size:12.5px;color:#b6c0e6;background:rgba(109,139,255,.09);
      border:1px solid rgba(109,139,255,.18);padding:14px 16px;border-radius:12px;line-height:1.75}
"""

html = (
    '<!DOCTYPE html><html lang="zh-CN"><head><meta charset="utf-8">'
    '<title>图标再创作 · 第二版</title><style>' + css + '</style></head><body>'
    '<h1>图标再创作 · 按产品形态设计</h1>'
    '<div class="sub">不绑死月牙，从 Dock / 灵动岛 / 液态玻璃 / 组件出发；黑底纯白单色、无渐变，附 48px 与 16px 观感</div>'
    '<div class="row">' + cards + '</div>'
    '<div class="foot"><b>我的推荐：C 叠层玻璃</b> —— 两块错位圆角面板，一块描边一块实心挖空，'
    '既有玻璃的层次又像桌面组件的叠放，16px 下轮廓依然清楚；B 最直白地讲出「岛 + Dock」，A 像开关，D 略像字母 L。'
    '名字不用被图案绑住：C 这种玻璃语言更配「Pane / Lunara」一类偏材质的名字，'
    '但 iceluna 也能用，最后再定就行。</div>'
    '</body></html>'
)
out.write_text(html, encoding='utf-8')
print('wrote', out, out.stat().st_size, 'bytes')
