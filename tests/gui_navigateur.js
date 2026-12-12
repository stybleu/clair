// V0.82 : un Chrome sans ecran qui ouvre la fenetre d'un programme gui (CLAIR_GUI_OPEN), pour les tests
// sur un ordinateur ou Playwright est installe. Il reste jusqu'a la fin du programme.
//   CLAIR_GUI_OPEN='node tests/gui_navigateur.js "$1"'   (NODE_PATH : la ou est playwright)
//   GUI_NAV_TAILLE=800x600 : la taille de la page ; GUI_NAV_PHOTO=fichier.png : une photo de la page a la fin
const { chromium } = require("playwright");
(async () => {
  const [lw, lh] = (process.env.GUI_NAV_TAILLE || "800x600").split("x").map(Number);
  const exe = ["/usr/bin/google-chrome", "/usr/bin/chromium", "/usr/bin/chromium-browser"].find((p) => require("fs").existsSync(p));
  const nav = await chromium.launch({ headless: true, executablePath: exe, args: ["--no-sandbox", "--disable-background-networking", "--disable-sync", "--no-first-run", "--disable-component-update"] });
  const page = await nav.newPage({ viewport: { width: lw, height: lh } });
  page.on("pageerror", (e) => process.stderr.write("page : " + e.message + "\n"));
  await page.goto(process.argv[2]);
  // GUI_NAV_GESTES="attendre 2000;toucher 200 300;glisser 200 300 100 300;photo f.png" : des gestes du doigt
  for (const g of (process.env.GUI_NAV_GESTES || "").split(";").filter(Boolean)) {
    const [quoi, ...a] = g.trim().split(/\s+/);
    const n = a.map(Number);
    if (quoi === "attendre") await page.waitForTimeout(n[0]);
    else if (quoi === "toucher") { await page.mouse.move(n[0], n[1]); await page.mouse.down(); await page.waitForTimeout(60); await page.mouse.up(); await page.waitForTimeout(100); }
    else if (quoi === "glisser") {
      await page.mouse.move(n[0], n[1]); await page.mouse.down();
      for (let k = 1; k <= 10; k++) { await page.mouse.move(n[0] + (n[2] - n[0]) * k / 10, n[1] + (n[3] - n[1]) * k / 10); await page.waitForTimeout(30); }
      await page.mouse.up(); await page.waitForTimeout(100);
    } else if (quoi === "photo") await page.screenshot({ path: a[0] });
  }
  const fin = Date.now() + Number(process.env.GUI_NAV_SECONDES || 120) * 1000;
  let photo = 0;
  while (Date.now() < fin) {
    const mot = await page.evaluate(() => document.getElementById("mot").textContent).catch(() => "");
    if (/terminé/.test(mot)) break;
    if (process.env.GUI_NAV_PHOTOS && photo < 40) {
      await page.screenshot({ path: process.env.GUI_NAV_PHOTOS + "_" + String(photo++).padStart(2, "0") + ".png" }).catch(() => {});
    }
    await new Promise((r) => setTimeout(r, Number(process.env.GUI_NAV_PAS || 100)));
  }
  if (process.env.GUI_NAV_PHOTO) await page.screenshot({ path: process.env.GUI_NAV_PHOTO }).catch(() => {});
  await nav.close();
})().catch((e) => { process.stderr.write("gui_navigateur : " + e.message + "\n"); process.exit(1); });
