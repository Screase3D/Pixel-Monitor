import sys, time, json, urllib.request
from playwright.sync_api import sync_playwright
port = sys.argv[1]; base = f"http://127.0.0.1:{port}"
st = lambda: json.load(urllib.request.urlopen(f"{base}/api/state?t=testtoken123"))
errs = []
with sync_playwright() as p:
    b = p.chromium.launch(executable_path="/usr/bin/google-chrome", args=["--no-sandbox"])
    pg = b.new_page(viewport={"width": 1120, "height": 800}, device_scale_factor=1, locale="de-DE")
    pg.on("pageerror", lambda e: errs.append(str(e)))
    pg.goto(f"{base}/?t=testtoken123"); time.sleep(3)
    # eigenen Sensor 1 waehlen
    pg.evaluate("document.querySelector('.prow[data-id=\"20\"]').scrollIntoView()")
    pg.select_option('.prow[data-id="20"] select', "lhm:/lpc/nct6798d/fan/1"); time.sleep(2.5)
    m = [x for x in st()["metrics"] if x["id"] == 20][0]
    print("custom1:", m["on"], m["sensor"], m["value"], m["unit"], m["shown"])
    pg.screenshot(path="i18n_custom.png")
    # Sperrmodus
    pg.click('.tab[data-tab="display"]'); pg.click('.field:has-text("Bei gesperrtem PC") button:has-text("Nur Uhr")'); time.sleep(0.6)
    print("offLocked:", st()["cfg"]["offLocked"])
    # Sprache wechseln
    pg.click('#langBox button:has-text("English")'); time.sleep(3)
    print("lang:", st()["cfg"]["lang"], "title:", pg.title())
    pg.screenshot(path="i18n_en_display.png")
    pg.click('.tab[data-tab="pages"]'); time.sleep(1.5); pg.screenshot(path="i18n_en_pages.png")
    pg.click('.tab[data-tab="system"]'); time.sleep(0.5); pg.screenshot(path="i18n_en_system.png")
    pg.click('.tab[data-tab="button"]'); time.sleep(0.5); pg.screenshot(path="i18n_en_button.png")
    # Pixel-Seite auf dem Display zeigen -> englische Sprueche?
    pg.click('.tab[data-tab="pages"]'); time.sleep(0.3)
    pg.click('.prow[data-id="99"] .show'); time.sleep(1.2)
    pg.screenshot(path="i18n_en_pixel.png", clip={"x":0,"y":0,"width":372,"height":340})
    print("ERRORS", errs)
    b.close()
