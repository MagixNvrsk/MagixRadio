#!/usr/bin/env python3
"""Generate English and Russian FNK0104 / PCM5102A wiring guides."""
from pathlib import Path
from reportlab.lib import colors
from reportlab.lib.pagesizes import A4
from reportlab.lib.styles import getSampleStyleSheet, ParagraphStyle
from reportlab.lib.units import mm
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.platypus import SimpleDocTemplate, Paragraph, Spacer, Table, TableStyle, PageBreak, KeepTogether
from reportlab.graphics.shapes import Drawing, Rect, String, Line

ROOT=Path(__file__).resolve().parent
BLUE=colors.HexColor("#1F4E79")
PALE=colors.HexColor("#E8EEF7")
RED=colors.HexColor("#B42318")
DARK=colors.HexColor("#24292F")

GUIDES={
"en":{
"title":"FNK0104 to external DAC — wiring and test guide",
"sub":"Freenove FNK0104 (2.8-inch) + PCM5102A (WCMCU-5102) line output",
"intro":"Connect the FNK0104 to a PCM5102A I2S DAC and a panel-mounted 3.5 mm stereo jack. The line output can feed an amplifier, powered AUX speakers or headphones. Verify the wiring with the test firmware before using the radio firmware.",
"warning":"POWER OFF before connecting or changing wires. Never connect DAC 3.3V and VCC at the same time. Verify every wire with a multimeter; colours are not guaranteed.",
"wiring":"Signal and power connections","head":["FNK0104 connector","Pin","DAC connection"],
"rows":[["P3 — IO2 IO3 IO14 IO21","IO2","DIN"],["P3 — IO2 IO3 IO14 IO21","IO14","BCK"],["P3 — IO2 IO3 IO14 IO21","IO21","LCK"],["P3 — IO2 IO3 IO14 IO21","IO3","Do not connect; insulate"],["P4 — I2C, pin 1","3V3","3.3V regulated supply"],["P4 — I2C, pin 2","GND","GND"],["P4 — I2C","SCL, SDA","Do not connect; insulate both"],["P2 — UART","—","Not used"],["DAC configuration","SCK (sometimes marked SCL)","GND — required"],["DAC configuration","FLT, DMP, FMT","GND"],["DAC configuration","XMT","3.3V"],["DAC power","VCC","Leave disconnected when using 3.3V"],["DAC output pads","L / G / R","Jack tip / sleeve / ring"]],
"coltitle":"Typical cable colours — always verify",
"colours":[["Connector","Red","Black","Yellow","Green"],["I2C (P4)","3.3V","GND","SCL — insulate","SDA — insulate"],["IO (P3)","IO2 → DIN","IO3 — insulate","IO14 → BCK","IO21 → LCK"]],
"colourwarn":"Important: black on the IO cable is IO3, NOT ground. Red is IO2, NOT power. Never rely on colours alone.",
"diagram_title":"Wiring overview","power":"Power and battery","powertext":["Preferred: power DAC 3.3V from P4 3V3. This is regulated and stable on battery. Leave DAC VCC disconnected.","If the DAC has no 3.3V pin, VCC may be powered from P2 UART 5V. On battery alone this pin carries battery voltage (about 3.5–4.2 V), not 5 V.","Use one lithium cell or multiple 18650 cells in parallel (1S) with protection. Never connect cells in series. Charging current is about 300 mA, so large packs take many hours."],
"materials":"What you need","items":["Freenove FNK0104 board with 2.8-inch display","PCM5102A DAC module (WCMCU-5102)","Panel-mount 3.5 mm stereo jack","Two 1.25 mm, 4-pin cables (one is included)","Digital multimeter"],
"steps":"Step-by-step","stepheads":["1. Identify ground and 3.3V on P4","2. Identify audio wires on P3","3. Connect the DAC (power OFF)","4. Test the audio output","5. Use the radio firmware"],
"stepslist":[["With the board OFF, use continuity mode to find the wire connected to the USB-C metal shell: GND. Mark it.","Power on. Measure DC voltage relative to GND. The wire at about 3.3 V is 3V3. Mark it.","Do not connect P4 SCL or SDA to the DAC. Insulate both; this bus is used by the touchscreen and other devices."],["Connect the second cable to P3, marked IO2 IO3 IO14 IO21.","Flash the identify firmware:","pio run -e identify -t upload","Measure each wire against GND. RED LED = IO2 → DIN; GREEN = IO14 → BCK; BLUE = IO21 → LCK.","IO3 is unused. Insulate it; do not connect it to ground."],["IO2 → DIN; IO14 → BCK; IO21 → LCK; P4 3V3 → DAC 3.3V; P4 GND → DAC GND.","Connect the panel jack: L → tip, R → ring, G → sleeve. The built-in FNK0104 jack remains available.","Confirm SCK → GND and FLT/DMP/FMT/XMT straps. Start with low amplifier or headphone volume."],["Flash the tone firmware:","pio run -e tone -t upload","The test repeats one beep on the left, two on the right, and three on both channels. The LED indicates the active group.","If the channels are correct and clean, the wiring is ready. Start at low volume."],["Install Radio Mundial v0.6.0 or later.","In Settings, select DAC output using the speaker icon.","PCM5102A is line-level, not a headphone amplifier. Begin at low volume."]],
"trouble":"Troubleshooting","problems":[["No sound","Check common GND, SCK → GND, and about 3.3 V between DAC 3.3V and GND. Confirm AUX input and DAC output selection."],["Distorted or intermittent sound","Check IO14 → BCK and IO21 → LCK; they may be swapped. Check every wire."],["Left and right reversed","Check jack wiring: L → tip and R → ring."],["Hum or background noise","Test on battery with USB disconnected. If noise disappears, a ground-loop audio isolator may help."],["Touchscreen stops responding","P4 SCL or SDA may touch another connection. Insulate both wires."],["Board will not boot","Make sure IO3 is unconnected. Disconnect DAC, boot, then reconnect only with power off."]],
"thanks":"Thanks to Jay (@jsissom) for identifying the SCK and 3.3V wiring details.",
"license":"License: see LICENSE-CONTENIDO.md in the repository."
},
"ru":{
"title":"FNK0104 и внешний ЦАП — схема подключения и проверка",
"sub":"Freenove FNK0104 (экран 2,8 дюйма) + PCM5102A (WCMCU-5102), линейный выход",
"intro":"Подключение FNK0104 к внешнему ЦАП PCM5102A I2S и панельному стереогнезду 3,5 мм. Линейный выход можно подключить к усилителю, активным колонкам с AUX или наушникам. Перед установкой основной прошивки проверьте соединения тестовыми программами.",
"warning":"Перед подключением и перестановкой проводов ПОЛНОСТЬЮ ОТКЛЮЧАЙТЕ ПИТАНИЕ. Не соединяйте одновременно 3.3V и VCC ЦАП. Проверяйте каждый провод мультиметром — цветам доверять нельзя.",
"wiring":"Соединения сигналов и питания","head":["Разъём FNK0104","Контакт","Подключение к ЦАП"],
"rows":[["P3 — IO2 IO3 IO14 IO21","IO2","DIN"],["P3 — IO2 IO3 IO14 IO21","IO14","BCK"],["P3 — IO2 IO3 IO14 IO21","IO21","LCK"],["P3 — IO2 IO3 IO14 IO21","IO3","Не подключать, изолировать"],["P4 — I2C, контакт 1","3V3","3.3V, стабилизированное питание"],["P4 — I2C, контакт 2","GND","GND"],["P4 — I2C","SCL, SDA","Не подключать, оба провода изолировать"],["P2 — UART","—","Не используется"],["Настройка ЦАП","SCK (на некоторых платах SCL)","GND — обязательно"],["Настройка ЦАП","FLT, DMP, FMT","GND"],["Настройка ЦАП","XMT","3.3V"],["Питание ЦАП","VCC","Оставить свободным при питании 3.3V"],["Выходные площадки ЦАП","L / G / R","Кончик / корпус / кольцо штекера"]],
"coltitle":"Типичные цвета проводов — обязательно проверьте",
"colours":[["Разъём","Красный","Чёрный","Жёлтый","Зелёный"],["I2C (P4)","3.3V","GND","SCL — изолировать","SDA — изолировать"],["IO (P3)","IO2 → DIN","IO3 — изолировать","IO14 → BCK","IO21 → LCK"]],
"colourwarn":"Важно: чёрный провод кабеля IO — IO3, а НЕ земля. Красный — IO2, а НЕ питание. Не полагайтесь только на цвет.",
"diagram_title":"Общая схема соединений","power":"Питание и аккумулятор","powertext":["Рекомендуется питать контакт 3.3V ЦАП от P4 3V3. Это стабилизированное напряжение, работающее и от аккумулятора. Контакт VCC ЦАП оставить свободным.","Если на ЦАП нет контакта 3.3V, VCC можно подключить к P2 UART 5V. При работе только от аккумулятора там будет напряжение батареи (примерно 3,5–4,2 В), а не 5 В.","Используйте один литиевый элемент или несколько 18650 параллельно (1S) с защитой. Последовательное соединение запрещено. Ток зарядки около 300 мА, поэтому ёмкие сборки заряжаются много часов."],
"materials":"Что потребуется","items":["Плата Freenove FNK0104 с экраном 2,8 дюйма","Модуль ЦАП PCM5102A (WCMCU-5102)","Панельное стереогнездо 3,5 мм","Два четырёхконтактных кабеля 1,25 мм (один в комплекте)","Цифровой мультиметр"],
"steps":"Пошаговое подключение","stepheads":["1. Найдите землю и 3.3V на P4","2. Определите сигнальные провода P3","3. Подключите ЦАП (питание выключено)","4. Проверьте звук","5. Используйте основную прошивку радио"],
"stepslist":[["При выключенной плате включите прозвонку. Провод, соединённый с металлическим корпусом USB-C, — GND. Пометьте его.","Включите плату. Измерьте постоянное напряжение относительно GND. Провод с напряжением около 3,3 В — 3V3. Пометьте его.","Не подключайте SCL и SDA P4 к ЦАП. Изолируйте оба провода: шина используется сенсорным экраном и другими устройствами."],["Подключите второй кабель к P3 с маркировкой IO2 IO3 IO14 IO21.","Загрузите тестовую прошивку identify:","pio run -e identify -t upload","Измерьте провода относительно GND. КРАСНЫЙ светодиод = IO2 → DIN; ЗЕЛЁНЫЙ = IO14 → BCK; СИНИЙ = IO21 → LCK.","IO3 не используется. Изолируйте его; не соединяйте с землёй."],["IO2 → DIN; IO14 → BCK; IO21 → LCK; P4 3V3 → 3.3V ЦАП; P4 GND → GND ЦАП.","Подключите панельное гнездо: L → кончик, R → кольцо, G → корпус. Штатное гнездо FNK0104 также останется доступным.","Проверьте SCK → GND и перемычки FLT/DMP/FMT/XMT. Установите низкую громкость усилителя или наушников."],["Загрузите тестовую прошивку tone:","pio run -e tone -t upload","Повторяются группы сигналов: один — в левом канале, два — в правом, три — в обоих. Светодиод показывает текущую группу.","Если каналы звучат правильно и без искажений, подключение выполнено верно. Начинайте с низкой громкости."],["Установите Radio Mundial версии 0.6.0 или новее.","В настройках выберите выход DAC с помощью значка динамика.","PCM5102A выдаёт линейный сигнал, а не усиленный сигнал для наушников. Начинайте с низкой громкости."]],
"trouble":"Поиск неисправностей","problems":[["Нет звука","Проверьте общую землю GND, SCK → GND и напряжение около 3,3 В между 3.3V и GND ЦАП. Убедитесь, что усилитель включён на AUX и выбран выход DAC."],["Искажённый или прерывистый звук","Проверьте IO14 → BCK и IO21 → LCK: их могли поменять местами. Проверьте каждый провод."],["Левый и правый каналы перепутаны","Проверьте гнездо: L → кончик штекера, R → кольцо."],["Фоновый гул или шум","Проверьте работу от аккумулятора при отключённом USB. Если шум исчез, может помочь аудиоизолятор земляной петли."],["Не работает сенсорный экран","Возможно, SCL или SDA P4 касаются другого контакта. Изолируйте оба провода."],["Плата не загружается","Убедитесь, что IO3 никуда не подключён. Отключите ЦАП, запустите плату и подключайте ЦАП только при выключенном питании."]],
"thanks":"Благодарность Jay (@jsissom) за уточнение подключения SCK и питания 3.3V.",
"license":"Лицензия: см. LICENSE-CONTENIDO.md в репозитории."
}
}

def register_fonts():
    regular=Path("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf")
    bold=Path("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf")
    if not regular.exists() or not bold.exists():
        raise RuntimeError("Install fonts-dejavu-core to generate Unicode PDFs.")
    pdfmetrics.registerFont(TTFont("Guide",str(regular)))
    pdfmetrics.registerFont(TTFont("GuideBold",str(bold)))


def wiring_diagram(lang):
    d=Drawing(500,190)
    # Main device blocks
    d.add(Rect(5,48,125,120,rx=5,ry=5,fillColor=colors.HexColor("#E8EEF7"),strokeColor=BLUE,strokeWidth=1.2))
    d.add(Rect(185,48,145,120,rx=5,ry=5,fillColor=colors.HexColor("#F4F6F8"),strokeColor=BLUE,strokeWidth=1.2))
    d.add(Rect(390,82,105,52,rx=5,ry=5,fillColor=colors.HexColor("#F8F1E5"),strokeColor=BLUE,strokeWidth=1.2))
    d.add(String(67,151,"FNK0104",fontName="Helvetica-Bold",fontSize=11,textAnchor="middle",fillColor=BLUE))
    d.add(String(67,136,"P3 · сигналы" if lang=="ru" else "P3 · audio pins",fontName="Guide" if lang=="ru" else "Helvetica",fontSize=8,textAnchor="middle"))
    d.add(String(67,68,"P4 · питание" if lang=="ru" else "P4 · power",fontName="Guide" if lang=="ru" else "Helvetica",fontSize=8,textAnchor="middle"))
    d.add(String(257,151,"PCM5102A DAC",fontName="Helvetica-Bold",fontSize=11,textAnchor="middle",fillColor=BLUE))
    d.add(String(257,136,"WCMCU-5102",fontSize=8,textAnchor="middle"))
    d.add(String(442,113,"гнездо 3,5 мм" if lang=="ru" else "3.5 mm jack",fontName="GuideBold" if lang=="ru" else "Helvetica-Bold",fontSize=9,textAnchor="middle"))
    d.add(String(442,98,"L · G · R",fontSize=8,textAnchor="middle"))
    # Signal wiring
    wires=[(143,"IO2 → DIN", "DIN", "#E67E22",145),
           (119,"IO14 → BCK","BCK","#2878B5",120),
           (95,"IO21 → LCK","LCK","#279A58",95)]
    for y,label,pin,col,dy in wires:
        d.add(Line(130,y,185,dy,strokeColor=colors.HexColor(col),strokeWidth=2.6))
        d.add(String(136,y+5,label,fontSize=7,fillColor=colors.HexColor(col)))
        d.add(String(190,dy-3,pin,fontName="Helvetica-Bold",fontSize=7))
    # Power and ground
    d.add(Line(130,72,185,72,strokeColor=colors.red,strokeWidth=2.6))
    d.add(String(136,77,"3V3 → 3.3V",fontSize=7,fillColor=colors.red))
    d.add(Line(130,57,185,57,strokeColor=colors.black,strokeWidth=2.6))
    d.add(String(136,43,"GND → GND",fontSize=7))
    # Output
    d.add(Line(330,108,390,108,strokeColor=colors.HexColor("#777777"),strokeWidth=2.8))
    d.add(String(360,116,"стерео" if lang=="ru" else "stereo",fontName="Guide" if lang=="ru" else "Helvetica",fontSize=7,textAnchor="middle",fillColor=colors.HexColor("#555555")))
    d.add(String(250,20,"IO3, SCL и SDA: НЕ ПОДКЛЮЧАТЬ — ИЗОЛИРОВАТЬ" if lang=="ru" else "IO3, SCL and SDA: NOT CONNECTED — INSULATE",fontName="GuideBold" if lang=="ru" else "Helvetica-Bold",fontSize=8,textAnchor="middle",fillColor=colors.HexColor("#B42318")))
    return d

def generate(lang,t):
    styles=getSampleStyleSheet()
    styles.add(ParagraphStyle(name="TitleG",fontName="GuideBold",fontSize=19,leading=23,textColor=BLUE,spaceAfter=4*mm))
    styles.add(ParagraphStyle(name="SubG",fontName="Guide",fontSize=9.5,leading=13,textColor=colors.HexColor("#555555"),spaceAfter=4*mm))
    styles.add(ParagraphStyle(name="HeadG",fontName="GuideBold",fontSize=13,leading=16,textColor=BLUE,spaceBefore=2*mm,spaceAfter=2*mm))
    styles.add(ParagraphStyle(name="SubHeadG",fontName="GuideBold",fontSize=9.5,leading=12,textColor=DARK,spaceBefore=2*mm,spaceAfter=1*mm))
    styles.add(ParagraphStyle(name="BodyG",fontName="Guide",fontSize=8.2,leading=11,textColor=DARK,spaceAfter=1.2*mm))
    styles.add(ParagraphStyle(name="TinyG",fontName="Guide",fontSize=6.8,leading=8.5,textColor=DARK))
    styles.add(ParagraphStyle(name="HeaderG",fontName="GuideBold",fontSize=6.8,leading=8.5,textColor=colors.white))
    styles.add(ParagraphStyle(name="CodeG",fontName="Courier",fontSize=8,leading=10,leftIndent=5*mm,textColor=BLUE,spaceAfter=1.5*mm))
    styles.add(ParagraphStyle(name="WarnG",fontName="GuideBold",fontSize=8,leading=11,textColor=RED,backColor=colors.HexColor("#FDECEC"),borderPadding=6,spaceBefore=2*mm,spaceAfter=3*mm))
    P=lambda s,st="BodyG":Paragraph(s,styles[st])
    story=[P(t["title"],"TitleG"),P(t["sub"],"SubG"),P(t["intro"]),P(t["warning"],"WarnG"),P(t["wiring"],"HeadG")]
    rows=[[P(x,"HeaderG") for x in t["head"]]]+[[P(x,"TinyG") for x in r] for r in t["rows"]]
    tab=Table(rows,colWidths=[65*mm,38*mm,77*mm],repeatRows=1)
    tab.setStyle(TableStyle([("BACKGROUND",(0,0),(-1,0),BLUE),("TEXTCOLOR",(0,0),(-1,0),colors.white),("GRID",(0,0),(-1,-1),.35,colors.HexColor("#AAB4C0")),("ROWBACKGROUNDS",(0,1),(-1,-1),[colors.white,PALE]),("VALIGN",(0,0),(-1,-1),"MIDDLE"),("LEFTPADDING",(0,0),(-1,-1),4),("RIGHTPADDING",(0,0),(-1,-1),4),("TOPPADDING",(0,0),(-1,-1),3),("BOTTOMPADDING",(0,0),(-1,-1),3)]))
    story += [tab,Spacer(1,2*mm),P(t["coltitle"],"SubHeadG")]
    ctab=Table([[P(x,"HeaderG" if i==0 else "TinyG") for x in r] for i,r in enumerate(t["colours"])],colWidths=[32*mm,32*mm,32*mm,42*mm,42*mm])
    ctab.setStyle(TableStyle([("BACKGROUND",(0,0),(-1,0),BLUE),("TEXTCOLOR",(0,0),(-1,0),colors.white),("GRID",(0,0),(-1,-1),.35,colors.HexColor("#AAB4C0")),("ROWBACKGROUNDS",(0,1),(-1,-1),[colors.white,PALE]),("VALIGN",(0,0),(-1,-1),"MIDDLE"),("LEFTPADDING",(0,0),(-1,-1),3),("RIGHTPADDING",(0,0),(-1,-1),3),("TOPPADDING",(0,0),(-1,-1),3),("BOTTOMPADDING",(0,0),(-1,-1),3)]))
    story += [ctab,P(t["colourwarn"],"WarnG"),PageBreak(),P(t["diagram_title"],"HeadG"),wiring_diagram(lang),P(t["power"],"HeadG")]
    story += [P("• "+x) for x in t["powertext"]]+[P(t["materials"],"HeadG")]
    story += [P("• "+x) for x in t["items"]]+[PageBreak(),P(t["steps"],"TitleG")]
    for h,items in zip(t["stepheads"],t["stepslist"]):
        story.append(P(h,"SubHeadG"))
        for line in items: story.append(P(line,"CodeG" if line.startswith("pio run") else "BodyG"))
    story += [PageBreak(),P(t["trouble"],"TitleG")]
    for h,b in t["problems"]: story.append(KeepTogether([P(h,"SubHeadG"),P(b)]))
    story += [Spacer(1,4*mm),P(t["thanks"]),P(t["license"],"TinyG")]
    out=ROOT/f"DAC_WIRING_FNK0104_{lang.upper()}.pdf"
    doc=SimpleDocTemplate(str(out),pagesize=A4,rightMargin=16*mm,leftMargin=16*mm,topMargin=14*mm,bottomMargin=14*mm,title=t["title"],author="Radio Mundial",invariant=1)
    def footer(canvas,document):
        canvas.saveState();canvas.setFont("Guide",7);canvas.setFillColor(colors.grey)
        canvas.drawString(16*mm,8*mm,"Radio Mundial · FNK0104 / PCM5102A")
        canvas.drawRightString(A4[0]-16*mm,8*mm,str(document.page));canvas.restoreState()
    doc.build(story,onFirstPage=footer,onLaterPages=footer)
    print(out)

if __name__=="__main__":
    register_fonts()
    for language,content in GUIDES.items(): generate(language,content)
