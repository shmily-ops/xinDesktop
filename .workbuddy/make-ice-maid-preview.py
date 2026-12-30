"""Preview page for the ice maid icon variants."""
from pathlib import Path
import base64, json

here = Path(__file__).parent
base = here / 'generated-images'
out = here / 'ice-maid-preview.html'

items = [
    ('角色设定', 'ice-maid-preview.png', '冰系女仆：荷叶边头饰、雪花围裙、蓝色领结、月亮与冰晶发夹、胶囊冰蓝发饰', ''),
    ('A · 白底板', 'ice-maid-A-white.png', '最干净，白色系女仆装最协调', ''),
    ('B · 深蓝玻璃板', 'ice-maid-B-dark.png', '抠白底让荷叶边变成黑锯齿，不适合', ''),
    ('C · 透明', 'ice-maid-C-transparent.png', '适合立绘，深色任务栏上头发会融', ''),
    ('D · 浅冰蓝板', 'ice-maid-D-iceblue.png', '荷叶边透出冰蓝底色，干净又贴 ice 主题', '推荐'),
]

data = {filename: 'data:image/png;base64,' + base64.b64encode((base / filename).read_bytes()).decode()
        for _, filename, _, _ in items}
keys = {'k' + str(i): filename for i, (_, filename, _, _) in enumerate(items)}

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
    '<img class="t16" data-key="k1"><img class="t16" data-key="k2"><img class="t16" data-key="k3"><img class="t16" data-key="k4">'
    '<span class="lbl2">A / B / C / D</span></div>'
    '<div class="taskbar light"><span class="lbl">浅色任务栏</span>'
    '<img class="t16" data-key="k1"><img class="t16" data-key="k2"><img class="t16" data-key="k3"><img class="t16" data-key="k4">'
    '<span class="lbl2">A / B / C / D</span></div>'
)

css = """
body{margin:0;background:#0e1017;color:#e8eaf2;font-family:"Segoe UI","Microsoft YaHei UI",sans-serif;padding:32px}
h1{font-size:19px;margin:0 0 6px;font-weight:600}
.sub{color:#8d93a8;font-size:12.5px;margin-bottom:24px}
.row{display:flex;gap:14px;flex-wrap:wrap}
.card{background:#171a24;border:1px solid rgba(255,255,255,.08);border-radius:16px;padding:15px;width:206px}
.head{display:flex;align-items:center;gap:8px;font-size:13px;margin-bottom:12px}
.badge{font-size:10.5px;background:#2c3e68;color:#cfe0ff;padding:3px 8px;border-radius:20px}
.big{background:#20242f;border-radius:12px;padding:12px;display:grid;place-items:center}
.big img{width:164px;height:164px}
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

script = '<script>var IMG=' + json.dumps({k: data[v] for k, v in keys.items()}) + ';' \
         'document.querySelectorAll("img[data-key]").forEach(function(el){el.src=IMG[el.dataset.key];});</script>'

html = (
    '<!DOCTYPE html><html lang="zh-CN"><head><meta charset="utf-8">'
    '<title>ice · 冰系女仆图标</title><style>' + css + '</style></head><body>'
    '<h1>ice · 冰系女仆角色图标</h1>'
    '<div class="sub">女仆装保留；鲸鱼尾等参考图品牌特征换成月亮 / 冰晶 / 雪花。图标用半身特写，全身立绘可留给关于页</div>'
    '<div class="row">' + cards + '</div>' + strip +
    '<div class="foot"><b>推荐 D 浅冰蓝板</b> —— 抠掉白底后荷叶边透出冰蓝底色，既干净又贴 ice 主题，'
    '白色围裙和蓝色领结保持原样，16px 下脸部与发色仍清楚。A 也很好只是偏素；'
    'B 的深色板会把白色荷叶边变成黑锯齿，C 适合做立绘。'
    '定稿后落地：packaging/ice.ico（16~256 九档）、两处 .rc 引用、显示名统一改成 ice。</div>'
    + script + '</body></html>'
)
out.write_text(html, encoding='utf-8')
print('wrote', out, out.stat().st_size, 'bytes')
