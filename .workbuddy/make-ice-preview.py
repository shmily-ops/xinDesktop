"""Preview page for the ice mascot icon variants."""
from pathlib import Path
import base64

here = Path(__file__).parent
base = here / 'generated-images'
out = here / 'ice-icon-preview.html'

items = [
    ('角色设定', 'ice-mascot-preview.png', '原创 Q 版半身：冰蓝渐变发、月亮发饰、冰晶、雪花水手领、胶囊发箍', ''),
    ('A · 白底板', 'ice-A-white.png', '最稳，但与深色玻璃风格不搭', ''),
    ('B · 深蓝玻璃板', 'ice-B-dark.png', '和 Dock / 灵动岛 / 深色菜单同一套语言，脸部与眼睛跳得出来', '推荐'),
    ('C · 透明', 'ice-C-transparent.png', '适合关于页立绘，深色任务栏上头发会融进背景', ''),
]

def b64(path):
    return 'data:image/png;base64,' + base64.b64encode(path.read_bytes()).decode()

data = {filename: b64(base / filename) for _, filename, _, _ in items}

cards = ''
for idx, (name, filename, desc, tag) in enumerate(items):
    key = 'k' + str(idx)
    badge = '<span class="badge">' + tag + '</span>' if tag else ''
    cards += (
        '<div class="card"><div class="head"><b>' + name + '</b>' + badge + '</div>'
        '<div class="big"><img data-key="' + key + '"></div>'
        '<div class="sizes"><div class="s48"><img data-key="' + key + '"></div>'
        '<div class="s16"><img data-key="' + key + '"></div></div>'
        '<div class="desc">' + desc + '</div>'
        '<div class="scale">256px / 48px / 16px</div></div>'
    )

strip = (
    '<div class="taskbar"><span class="lbl">深色任务栏</span>'
    '<img class="t16" data-key="k1"><img class="t16" data-key="k2"><img class="t16" data-key="k3">'
    '<span class="lbl2">A / B / C</span></div>'
    '<div class="taskbar light"><span class="lbl">浅色任务栏</span>'
    '<img class="t16" data-key="k1"><img class="t16" data-key="k2"><img class="t16" data-key="k3">'
    '<span class="lbl2">A / B / C</span></div>'
)
import json
script = '<script>var IMG=' + json.dumps({'k' + str(i): data[fn] for i, (_, fn, _, _) in enumerate(items)}) + ';' \
         'document.querySelectorAll("img[data-key]").forEach(function(el){el.src=IMG[el.dataset.key];});</script>'

css = """
body{margin:0;background:#0e1017;color:#e8eaf2;font-family:"Segoe UI","Microsoft YaHei UI",sans-serif;padding:32px}
h1{font-size:19px;margin:0 0 6px;font-weight:600}
.sub{color:#8d93a8;font-size:12.5px;margin-bottom:24px}
.row{display:flex;gap:16px;flex-wrap:wrap}
.card{background:#171a24;border:1px solid rgba(255,255,255,.08);border-radius:16px;padding:16px;width:216px}
.head{display:flex;align-items:center;gap:8px;font-size:13.5px;margin-bottom:12px}
.badge{font-size:10.5px;background:#2c3e68;color:#cfe0ff;padding:3px 8px;border-radius:20px}
.big{background:#20242f;border-radius:12px;padding:12px;display:grid;place-items:center}
.big img{width:172px;height:172px}
.sizes{display:flex;align-items:center;gap:22px;margin:14px 0 10px;padding-left:8px}
.s48 img{width:48px;height:48px}.s16 img{width:16px;height:16px}
.desc{font-size:11.5px;color:#a7adc0;line-height:1.6;min-height:56px}
.scale{font-size:10.5px;color:#666d82;margin-top:8px}
.taskbar{margin-top:14px;background:#14161d;border:1px solid rgba(255,255,255,.07);border-radius:10px;
         padding:12px 16px;display:flex;align-items:center;gap:18px}
.taskbar.light{background:#e9ebf2;border-color:rgba(0,0,0,.08)}
.lbl{font-size:11.5px;color:#8d93a8;width:78px}
.taskbar.light .lbl,.taskbar.light .lbl2{color:#6a7080}
.t16{width:16px;height:16px}
.lbl2{font-size:10.5px;color:#666d82;margin-left:auto}
.foot{margin-top:24px;font-size:12.5px;color:#b6c0e6;background:rgba(109,139,255,.09);
      border:1px solid rgba(109,139,255,.18);padding:14px 16px;border-radius:12px;line-height:1.75}
"""

html = (
    '<!DOCTYPE html><html lang="zh-CN"><head><meta charset="utf-8">'
    '<title>ice · 拟人化角色图标</title><style>' + css + '</style></head><body>'
    '<h1>ice · 拟人化角色图标</h1>'
    '<div class="sub">应用名 ice；原创 Q 版角色，只取参考图的画风与冰蓝渐变发色。图标用半身特写，全身立绘可留给关于页</div>'
    '<div class="row">' + cards + '</div>' + strip +
    '<div class="foot"><b>推荐 B 深蓝玻璃板</b> —— 和刚统一的深色玻璃菜单、Dock 胶囊是同一套语言；'
    '抠掉白底后衣服变成深色带雪花，反而更像冰晶质感，16px 下眼睛和脸仍然清楚。'
    'A 在任何主题都稳但风格脱节，C 适合做立绘不适合做图标。'
    '定稿后落地：packaging/ice.ico（16~256 九档）、两处 .rc 引用、以及把显示名统一改成 ice。</div>'
    + script + '</body></html>'
)
out.write_text(html, encoding='utf-8')
print('wrote', out, out.stat().st_size, 'bytes')
