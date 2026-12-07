"""Shopping checklist for FAM-PROTO (Persian Excel), from the assembly BOM + what is already bought.
Run: python make_list.py   ->  FAM-PROTO_shopping.xlsx
Edit BOUGHT below when more parts are bought."""
import csv, os
from openpyxl import Workbook
from openpyxl.styles import Alignment, Font, PatternFill, Border, Side

HERE = os.path.dirname(os.path.abspath(__file__))
BOM = os.path.join(HERE, "..", "pcb", "assembly", "FAM-PROTO_BOM.csv")

# first designator of a BOM line -> (status, what was bought, note)
# status: "ok" bought, "?" probably bought (check), missing otherwise
BOUGHT = {
    "D1":     ("ok", "SM5822 SMA (جوان الکترونیک، ردیف 1)", "معادل SS34"),
    "R101":   ("ok", "4.7K 1206 1% (ردیف 2)", ""),
    "C7":     ("ok", "10uF 0805 X5R 16V Samsung (ردیف 3)", ""),
    "U6":     ("ok", "AMS1117-3.3 (ردیف 6)", "نسخه کپی؛ برای برد نمونه کافی است"),
    "LED101": ("ok", "LED SMD 0805 RED (ردیف 7)", ""),
    "D101":   ("ok", "1N4148W (ردیف 8)", ""),
    "R111":   ("ok", "10K 0603 1% (ردیف 9)", ""),
    "R2":     ("ok", "10K 0603 1% (ردیف 9)", "باید 1% باشد؛ هست"),
    "R7":     ("ok", "4.7K 0603 1% (ردیف 10)", ""),
    "C1":     ("ok", "100uF 50V SMD 8x10.5 (ردیف 11)", ""),
    "CW3":    ("ok", "Tantalum 100uF 6.3V case B (ردیف 12)", ""),
    "R3":     ("ok", "100K 0603 1% (ردیف 13)", ""),
    "R30":    ("ok", "100K 0603 1% (ردیف 13)", "باید 1% باشد؛ هست"),
    "LED1":   ("ok", "LED SMD 0805 GREEN (ردیف 16)", "Vf=2.8V، برای همین R4 شد 330 اهم"),
    "D3":     ("ok", "SS16 (ردیف 17)", ""),
    "C5":     ("?", "احتمالاً ردیف 5 (Samwha 1206، 4 عدد)", "در PDF بریده شده: باید 22uF و حداقل 10V باشد"),
    "U3":     ("", "", "یکی قبلاً روی Discovery لحیم شده؛ برای این برد نو بخرید"),
    "U101":   ("", "", "نوع SMD (پایه‌های خم‌شده به بیرون، S)، نه DIP سوراخ‌دار"),
    "C8":     ("?", "احتمالاً ردیف 15 (تانتالیوم AVX، 2 عدد، بازسازی‌شده)", "باید 22uF و حداقل 10V، بسته B باشد"),
}
EXTRA = [  # not in the BOM but needed
    ("JP1 JP2", 2, "کلاهک جامپر 2.54mm (Jumper cap)", "", "برای JP1 و JP2"),
]

SIZE = {
    "D_SMA": "SMA", "D_SMB": "SMB", "D_SOD-123": "SOD-123", "D_SOD-323F": "SOD-323",
    "Fuse_1812_4532Metric": "1812", "L_Bourns-SRN6028": "6x6 mm", "CP_EIA-3528-21_Kemet-B": "3528 (Case B)",
    "CP_Elec_8x10": "قطر 8mm", "SMDIP-4_W9.53mm": "DIP-4 SMD", "SOIC-8_5.3x5.3mm_P1.27mm": "SOIC-8 (208mil)",
    "SOT-223-3_TabPin2": "SOT-223", "SOT-23-5": "SOT-23-5", "SOT-23-6": "SOT-23-6",
    "PinHeader_1x02_P2.54mm_Vertical": "1x2 گام 2.54", "PinHeader_1x04_P2.54mm_Vertical": "1x4 گام 2.54",
    "PinHeader_2x05_P2.54mm_Vertical": "2x5 گام 2.54", "PinHeader_2x16_P2.54mm_Vertical": "2x16 گام 2.54",
    "SW_PUSH_6mm": "6x6 mm",
    "TerminalBlock_Phoenix_MKDS-1,5-2-5.08_1x02_P5.08mm_Horizontal": "2 پیچ، گام 5.08",
    "TerminalBlock_Phoenix_MKDS-1,5-8-5.08_1x08_P5.08mm_Horizontal": "8 پیچ، گام 5.08",
}
FA = {"SMD": "SMD", "THT": "پایه‌دار"}
STATUS = {"ok": ("خریده شد ✔", "C6EFCE"), "?": ("نامعلوم — بررسی شود", "FFEB9C"), "": ("مانده — باید خرید", "FFC7CE")}

rows = list(csv.reader(open(BOM, encoding="utf-8-sig")))[1:]
wb = Workbook()
ws = wb.active
ws.title = "خرید قطعات"
ws.sheet_view.rightToLeft = True
head = ["ردیف", "وضعیت", "نام روی برد", "تعداد لازم", "پیشنهاد خرید (با یدک)", "مقدار", "بسته / اندازه",
        "مشخصات برای جستجو (انگلیسی)", "چه چیزی خریده شد", "توضیح"]
ws.append(head)
thin = Side(style="thin", color="999999")
n_ok = n_q = n_miss = 0
for i, (refs, qty, value, fp, mount, what) in enumerate(rows, 1):
    first = refs.split()[0]
    st, got, note = BOUGHT.get(first, ("", "", ""))
    qty = int(qty)
    spare = qty + max(2, qty // 5) if mount == "SMD" else qty + (1 if qty < 4 else 0)
    size = fp.split("_")[1] if fp.startswith(("R_", "C_", "LED_")) else SIZE.get(fp, fp)
    ws.append([i, STATUS[st][0], refs, qty, spare, value, f"{size} ({FA.get(mount, mount)})", what, got, note])
    for c in ws[ws.max_row]:
        c.fill = PatternFill("solid", fgColor=STATUS[st][1])
    n_ok += st == "ok"; n_q += st == "?"; n_miss += st == ""
for refs, qty, what, got, note in EXTRA:
    ws.append([ws.max_row, STATUS[""][0], refs, qty, qty + 2, "Jumper cap", "2.54 mm", what, got, note])
    for c in ws[ws.max_row]:
        c.fill = PatternFill("solid", fgColor=STATUS[""][1])
    n_miss += 1
for c in ws[1]:
    c.font = Font(bold=True, color="FFFFFF")
    c.fill = PatternFill("solid", fgColor="305496")
for row in ws.iter_rows():
    for c in row:
        c.alignment = Alignment(wrap_text=True, vertical="center", horizontal="right" if c.column > 3 else "center")
        c.border = Border(left=thin, right=thin, top=thin, bottom=thin)
for col, w in zip("ABCDEFGHIJ", (6, 20, 28, 9, 12, 16, 18, 55, 38, 40)):
    ws.column_dimensions[col].width = w
ws.freeze_panes = "A2"
ws.auto_filter.ref = ws.dimensions
r = ws.max_row + 2
for txt in (f"خلاصه: {n_ok} ردیف خریده شد · {n_q} ردیف نامعلوم · {n_miss} ردیف مانده",
            "قاعده خازن: ولتاژ بالاتر همیشه مجاز است (ظرفیت و اندازه همان باشد)؛ ولتاژ پایین‌تر نه. سرامیکی: X5R یا X7R، نه Y5V.",
            "قاعده مقاومت: فقط R1، R2، R30، R31 باید 1% باشند؛ بقیه 5% هم خوب است.",
            "اگر قطعه‌ای پیدا نشد، اسمش را برای Claude بفرستید تا جایگزین پیشنهاد شود."):
    ws.cell(r, 2, txt).font = Font(bold=True)
    ws.merge_cells(start_row=r, start_column=2, end_row=r, end_column=10)
    r += 1
ws.print_options.gridLines = True
ws.page_setup.orientation = "landscape"
ws.page_setup.fitToWidth = 1
ws.sheet_properties.pageSetUpPr.fitToPage = True
ws.page_setup.fitToHeight = 0
out = os.path.join(HERE, "FAM-PROTO_shopping.xlsx")
wb.save(out)
print(f"{out}: {n_ok} bought, {n_q} check, {n_miss} to buy")
