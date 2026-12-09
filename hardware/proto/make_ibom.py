"""Interactive soldering guide (one self-contained HTML page, Persian UI).

Click a row -> those parts light up on the board drawing; click a part on the board -> its row.
Tick a row when soldered (kept in the browser).  Rows are in soldering order: small SMD first,
ICs, the rest of the SMD parts, then through-hole parts.  Red pad = pin 1 / diode cathode /
capacitor +.

Needs KiCad's Python (pcbnew) and the BOM from make_assembly.py:
  "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" make_ibom.py
Output: hardware/pcb/assembly/FAM-PROTO_soldering.html
"""
import csv
import json
import os
import re

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
PCB = os.path.join(HERE, "kicad", "FAM-PROTO.kicad_pcb")
ADIR = os.path.join(HERE, "..", "pcb", "assembly")
BOM = os.path.join(ADIR, "FAM-PROTO_BOM.csv")
OUT = os.path.join(ADIR, "FAM-PROTO_soldering.html")
NM = 1e6
POLAR = re.compile(r"^(D|LED|U|Q)\d|^CW3$|^C8$|^C1$")   # parts that only go in one way round


def mm(v):
    return round(v / NM, 3)


def polys(item, layer):
    ps = pcbnew.SHAPE_POLY_SET()
    item.TransformShapeToPolygon(ps, layer, 0, 5000, pcbnew.ERROR_INSIDE)
    out = []
    for i in range(ps.OutlineCount()):
        o = ps.Outline(i)
        out.append([[mm(o.CPoint(j).x), mm(o.CPoint(j).y)] for j in range(o.PointCount())])
    return out


def order(row):
    fp, ref = row["Footprint"], row["Designator"]
    if row["Mount"] == "THT":
        return 4
    if re.match(r"^[RC]_0[68]0", fp):
        return 1
    if ref.startswith("U"):
        return 2
    return 3


def main():
    board = pcbnew.LoadBoard(PCB)
    bb = board.GetBoardEdgesBoundingBox()
    edges = []
    for d in board.GetDrawings():
        if d.GetLayer() == pcbnew.Edge_Cuts:
            edges += polys(d, pcbnew.Edge_Cuts)
    tracks = [[mm(t.GetStart().x), mm(t.GetStart().y), mm(t.GetEnd().x), mm(t.GetEnd().y), mm(t.GetWidth())]
              for t in board.GetTracks() if t.GetLayer() == pcbnew.F_Cu and t.GetClass() == "PCB_TRACK"]
    parts = {}
    for fp in board.GetFootprints():
        ref = fp.GetReference()
        if ref.startswith(("H", "MH")) and not fp.Pads() or ref.startswith("REF"):
            continue
        pads = []
        for p in fp.Pads():
            for poly in polys(p, pcbnew.F_Cu):
                pads.append({"p": poly, "one": p.GetNumber() in ("1", "A") and len(fp.Pads()) > 1})
        silk = []
        for g in fp.GraphicalItems():
            if g.GetLayer() in (pcbnew.F_Fab,) and g.GetClass() == "PCB_SHAPE":
                silk += polys(g, g.GetLayer())
        b = fp.GetBoundingBox(False)
        parts[ref] = {"pads": pads, "silk": silk, "val": fp.GetValue(),
                      "bb": [mm(b.GetX()), mm(b.GetY()), mm(b.GetWidth()), mm(b.GetHeight())],
                      "c": [mm(fp.GetPosition().x), mm(fp.GetPosition().y)]}
    rows = []
    with open(BOM, encoding="utf-8-sig") as f:
        for r in csv.DictReader(f):
            refs = sorted(re.split(r"[ ,]+", r["Designator"].strip()),
                          key=lambda s: (re.sub(r"\d", "", s), int(re.sub(r"\D", "", s) or 0)))
            missing = [x for x in refs if x not in parts]
            if missing:
                raise SystemExit(f"BOM parts not on the board: {missing}")
            rows.append({"refs": refs, "val": r["Value"], "fp": r["Footprint"], "buy": r["What to buy"],
                         "tht": r["Mount"] == "THT", "polar": any(POLAR.search(x) for x in refs), "o": order(r)})
    rows.sort(key=lambda r: (r["o"], r["fp"], r["val"]))
    data = {"bb": [mm(bb.GetX()), mm(bb.GetY()), mm(bb.GetWidth()), mm(bb.GetHeight())],
            "edges": edges, "tracks": tracks, "parts": parts, "rows": rows}
    html = TEMPLATE.replace("/*DATA*/", json.dumps(data, separators=(",", ":")))
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(html)
    n = sum(len(r["refs"]) for r in rows)
    print(f"wrote {OUT}: {len(rows)} rows, {n} parts")


TEMPLATE = r"""<!DOCTYPE html>
<html lang="fa" dir="rtl"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>FAM-PROTO - راهنمای لحیم‌کاری</title>
<style>
*{box-sizing:border-box}
body{margin:0;font-family:Tahoma,"Segoe UI",sans-serif;font-size:13px;background:#f4f4f2;color:#222;display:flex;height:100vh}
#side{width:46%;min-width:420px;display:flex;flex-direction:column;border-left:1px solid #ccc;background:#fff}
#top{padding:8px 10px;border-bottom:1px solid #ddd}
#top h1{font-size:15px;margin:0 0 6px}
#top input[type=search]{width:100%;padding:6px;font-size:13px}
#bar{height:8px;background:#e5e5e5;border-radius:4px;margin-top:6px;overflow:hidden}
#bar div{height:100%;background:#3a9a4a;width:0}
#stat{font-size:12px;color:#555;margin-top:3px}
#list{overflow:auto;flex:1}
table{border-collapse:collapse;width:100%}
th{position:sticky;top:0;background:#eee;font-weight:normal;text-align:right;padding:5px;font-size:12px}
td{padding:5px;border-bottom:1px solid #eee;vertical-align:top}
tr.row{cursor:pointer}
tr.row:hover{background:#fff6dc}
tr.sel{background:#ffe7a8!important}
tr.done td{color:#999}
tr.done td.v{text-decoration:line-through}
tr.stage td{background:#dde8f5;font-weight:bold;cursor:default}
td.r{direction:ltr;text-align:left;font-family:Consolas,monospace;font-size:12px;max-width:180px}
td.v{direction:ltr;text-align:left;font-weight:bold}
td.b{direction:ltr;text-align:left;font-size:11px;color:#666}
.pol{color:#c00;font-size:11px;white-space:nowrap}
#main{flex:1;position:relative}
svg{width:100%;height:100%;display:block;cursor:grab;background:#1d3b2a}
#help{font-size:12px;line-height:1.7;margin-top:5px;background:#fafafa;padding:4px 7px;border:1px solid #e3e3e3;border-radius:4px}#help summary{cursor:pointer;color:#357}
.k{display:inline-block;width:12px;height:12px;vertical-align:middle;border:1px solid #444;margin:0 3px}
#tip{position:absolute;pointer-events:none;background:#000c;color:#fff;padding:3px 7px;border-radius:4px;font-size:12px;direction:ltr;display:none}
button{font-family:inherit;font-size:12px;padding:3px 8px;margin-top:5px}
</style></head><body>
<div id="side">
 <div id="top">
  <h1>FAM-PROTO v0.1 — راهنمای لحیم‌کاری</h1>
  <input type="search" id="q" placeholder="جستجو: نام قطعه (R4) یا مقدار (100nF)">
  <div id="bar"><div></div></div><div id="stat"></div>
<details id="help" open><summary>راهنما</summary>روی یک ردیف کلیک کنید تا جای آن قطعه‌ها <b style="color:#e08000">نارنجی</b> شود؛ روی قطعه در تصویر کلیک کنید تا ردیفش پیدا شود.
 چرخ موس = بزرگ‌نمایی، کشیدن = جابجایی، دوبار کلیک = اندازهٔ اول.<br>
 <span class="k" style="background:#d33"></span>پد قرمز = پایهٔ ۱ آی‌سی / <b>کاتد</b> دیود و LED / <b>مثبت (+)</b> خازن تانتالیوم و الکترولیت
 <span class="k" style="background:#c9a64a"></span>پدهای دیگر
 <span class="k" style="background:#3a9a4a"></span>لحیم‌شده (تیک خورده)
 &nbsp; <span class="pol">⚠ جهت‌دار</span> = برعکس نگذارید</details>
  <button id="reset">پاک کردن همه تیک‌ها</button>
 </div>
 <div id="list"><table><thead><tr><th>✔</th><th>مقدار</th><th>تعداد</th><th>نام قطعه‌ها</th><th>بسته</th></tr></thead><tbody id="tb"></tbody></table></div>
</div>
<div id="main"><svg id="svg"></svg><div id="tip"></div>

</div>
<script>
const D=/*DATA*/;
const KEY="fam-proto-solder-v1";
let done=new Set(JSON.parse(localStorage.getItem(KEY)||"[]"));
const STAGES={1:"مرحله ۱ — مقاومت و خازن‌های ریز (0603 / 0805)",2:"مرحله ۲ — آی‌سی‌ها",3:"مرحله ۳ — بقیهٔ قطعه‌های SMD",4:"مرحله ۴ — قطعه‌های پایه‌دار (هدر، ترمینال، کلید)"};
const NS="http://www.w3.org/2000/svg",svg=document.getElementById("svg"),tb=document.getElementById("tb"),tip=document.getElementById("tip");
const el=(n,a,p)=>{const e=document.createElementNS(NS,n);for(const k in a)e.setAttribute(k,a[k]);if(p)p.appendChild(e);return e};
const pts=p=>p.map(q=>q[0]+","+q[1]).join(" ");
const refRow={};D.rows.forEach((r,i)=>r.refs.forEach(x=>refRow[x]=i));
// board
const [bx,by,bw,bh]=D.bb,m=3;let vb=[bx-m,by-m,bw+2*m,bh+2*m];const vb0=vb.slice();
const setVB=()=>svg.setAttribute("viewBox",vb.join(" "));setVB();
const g=el("g",{},svg);
D.edges.forEach(p=>el("polygon",{points:pts(p),fill:"#0f5c33",stroke:"#cfcfcf","stroke-width":.15},g));
const tg=el("g",{stroke:"#2f7d4f","stroke-linecap":"round",opacity:.7},g);
D.tracks.forEach(t=>el("line",{x1:t[0],y1:t[1],x2:t[2],y2:t[3],"stroke-width":t[4]},tg));
const fpEl={};
for(const ref in D.parts){const P=D.parts[ref],fg=el("g",{class:"fp"},g);fg.dataset.ref=ref;
 const hl=el("rect",{x:P.bb[0]-.3,y:P.bb[1]-.3,width:P.bb[2]+.6,height:P.bb[3]+.6,rx:.4,fill:"transparent",stroke:"none","stroke-width":.35},fg);
 P.silk.forEach(p=>el("polygon",{points:pts(p),fill:"#e8e8e8",opacity:.55},fg));
 P.pads.forEach(p=>el("polygon",{points:pts(p.p),fill:p.one?"#d33":"#c9a64a"},fg));
 const lab=el("text",{x:P.c[0],y:P.c[1],"font-size":Math.max(.55,Math.min(1.4,Math.min(P.bb[2],P.bb[3])*.45)),fill:"#fff","text-anchor":"middle","dominant-baseline":"central","font-family":"Consolas,monospace","pointer-events":"none",opacity:.85,direction:"ltr"},fg);lab.textContent=ref;
 fpEl[ref]={g:fg,hl};
 fg.addEventListener("mousemove",e=>{tip.style.display="block";tip.textContent=ref+"  "+P.val;const r=svg.parentNode.getBoundingClientRect();tip.style.left=(e.clientX-r.left+12)+"px";tip.style.top=(e.clientY-r.top+12)+"px"});
 fg.addEventListener("mouseleave",()=>tip.style.display="none");
 fg.addEventListener("click",e=>{if(moved)return;const i=refRow[ref];if(i!==undefined){select(i,ref);trs[i].scrollIntoView({block:"center"})}});
}
// table
const trs=[];let last=0;
D.rows.forEach((r,i)=>{if(r.o!==last){last=r.o;const s=document.createElement("tr");s.className="stage";s.innerHTML=`<td colspan=5>${STAGES[r.o]}</td>`;s.dataset.stage=r.o;tb.appendChild(s)}
 const tr=document.createElement("tr");tr.className="row";
 tr.innerHTML=`<td><input type=checkbox></td><td class=v>${r.val}${r.polar?'<div class=pol>⚠ جهت‌دار</div>':''}</td><td>${r.refs.length}</td><td class=r>${r.refs.join(" ")}</td><td class=b>${r.fp.replace(/_/g," ")}<br>${r.buy}</td>`;
 const cb=tr.querySelector("input");cb.checked=r.refs.every(x=>done.has(x));
 cb.addEventListener("click",e=>{e.stopPropagation();r.refs.forEach(x=>cb.checked?done.add(x):done.delete(x));save()});
 tr.addEventListener("click",()=>select(i));tb.appendChild(tr);trs.push(tr)});
let cur=-1;
function select(i,one){cur=i;trs.forEach((t,j)=>t.classList.toggle("sel",j===i));paint(one)}
function paint(one){const sel=cur>=0?new Set(D.rows[cur].refs):new Set();
 for(const ref in fpEl){const f=fpEl[ref],s=sel.has(ref),d=done.has(ref);
  f.hl.setAttribute("fill",s?"rgba(255,150,0,.35)":d?"rgba(60,170,80,.35)":"transparent");
  f.hl.setAttribute("stroke",s?(ref===one?"#fff":"#ff9a00"):"none");
  f.g.style.opacity=cur>=0&&!s?.55:1}
 trs.forEach((t,j)=>t.classList.toggle("done",D.rows[j].refs.every(x=>done.has(x))));
 const n=Object.keys(D.parts).filter(x=>refRow[x]!==undefined),k=n.filter(x=>done.has(x)).length;
 document.querySelector("#bar div").style.width=(100*k/n.length)+"%";
 document.getElementById("stat").textContent=`${k} از ${n.length} قطعه لحیم شده — ${D.rows.length} ردیف`}
function save(){localStorage.setItem(KEY,JSON.stringify([...done]));paint()}
document.getElementById("reset").onclick=()=>{if(confirm("همه تیک‌ها پاک شود؟")){done.clear();trs.forEach(t=>t.querySelector("input").checked=false);save()}};
document.getElementById("q").addEventListener("input",e=>{const q=e.target.value.trim().toLowerCase();
 trs.forEach((t,i)=>{const r=D.rows[i];t.style.display=!q||r.val.toLowerCase().includes(q)||r.refs.some(x=>x.toLowerCase()===q||x.toLowerCase().startsWith(q))?"":"none"});
 tb.querySelectorAll("tr.stage").forEach(s=>s.style.display=q?"none":"");
 const vis=trs.findIndex(t=>t.style.display!=="none");if(q&&vis>=0)select(vis)});
// zoom / pan
let drag=null,moved=false;
svg.addEventListener("wheel",e=>{e.preventDefault();const r=svg.getBoundingClientRect(),s=Math.max(vb[2]/r.width,vb[3]/r.height);
 const cx=vb[0]+(e.clientX-r.left-(r.width-vb[2]/s)/2)*s,cy=vb[1]+(e.clientY-r.top-(r.height-vb[3]/s)/2)*s,f=e.deltaY>0?1.2:1/1.2;
 vb=[cx-(cx-vb[0])*f,cy-(cy-vb[1])*f,vb[2]*f,vb[3]*f];setVB()},{passive:false});
svg.addEventListener("mousedown",e=>{drag=[e.clientX,e.clientY,vb[0],vb[1]];moved=false;svg.style.cursor="grabbing"});
window.addEventListener("mousemove",e=>{if(!drag)return;const r=svg.getBoundingClientRect(),s=Math.max(vb[2]/r.width,vb[3]/r.height);
 if(Math.abs(e.clientX-drag[0])+Math.abs(e.clientY-drag[1])>3)moved=true;vb[0]=drag[2]-(e.clientX-drag[0])*s;vb[1]=drag[3]-(e.clientY-drag[1])*s;setVB()});
window.addEventListener("mouseup",()=>{drag=null;svg.style.cursor="grab";setTimeout(()=>moved=false,0)});
svg.addEventListener("dblclick",()=>{vb=vb0.slice();setVB()});
paint();
</script></body></html>
"""

if __name__ == "__main__":
    main()
