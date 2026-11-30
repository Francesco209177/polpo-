// Sentinella Wi-Fi in Polpo Studio nell'app (pagine di site/build.py --app), con lo schermo di un telefono.
// Prima con un Polpo finto (risposte e eventi scritti qui, come da studio/docs/PROTOCOLLO_POLPO_LINK.md), poi con il
// Polpo virtuale, cioè il firmware vero compilato per il browser: se quel firmware non ha ancora la Sentinella
// (wids.state → unknown_cmd) la seconda prova si salta, e lo dice. Si eseguono solo se APP_DIR indica la cartella
// costruita.
import test, { before, after } from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { chromium, devices, servi } from "./aiuto.mjs";

const APP = process.env.APP_DIR ? path.resolve(process.env.APP_DIR) : "";
const salta = APP && fs.existsSync(path.join(APP, "studio/index.html")) ? false : "APP_DIR non indicata: prove della Sentinella Wi-Fi saltate";

let server, browser;
before(async () => {
  if (salta) return;
  server = await servi(APP);
  browser = await chromium.launch();
});
after(async () => {
  await browser?.close();
  await server?.chiudi();
});

async function apriStudio() {
  const contesto = await browser.newContext({ ...devices["Pixel 7"], reducedMotion: "reduce", acceptDownloads: true });
  const pagina = await contesto.newPage();
  const problemi = [];
  pagina.on("console", (m) => { if (m.type() === "error") problemi.push("console: " + m.text()); });
  pagina.on("pageerror", (e) => problemi.push("errore: " + e));
  pagina.on("request", (r) => { if (!r.url().startsWith(new URL(server.base).origin)) problemi.push("richiesta esterna: " + r.url()); });
  await pagina.goto(server.base + "studio/", { waitUntil: "networkidle" });
  return { pagina, contesto, problemi };
}

const statoFunzione = (p, id) => p.evaluate((x) => document.querySelector(`#st-moduli [data-funzione="${x}"]`)?.dataset.stato, id);
const avviso = (p, testo, timeout = 10000) => p.waitForFunction((t) => document.getElementById("st-avviso").textContent.includes(t), testo, { timeout });
const W = (sel) => `#m-wifi ${sel}`;

/**
 * Un Polpo finto collegato «via USB»: risponde ai comandi wids.* e ai file come il firmware 0.7.0 (secondo il
 * contratto), e registra le richieste in window.__finto.
 */
function collegaFinto() {
  return import(new URL("../assets/js/studio/link/client.js", document.baseURI).href).then(({ ErroreLink }) => {
    const f = { richieste: [], file: {}, attiva: false, senzaSentinella: false };
    const reti = [
      { ssid: "Casa", bssid: "02:00:00:00:10:01", channel: 6, auth: "wpa2", rssi: -48, mine: false },
      { ssid: "Casa", bssid: "02:00:00:00:66:01", channel: 6, auth: "open", rssi: -41, mine: false },
      { ssid: "", bssid: "02:00:00:00:10:02", channel: 11, auth: "open", rssi: -70, mine: false },
    ];
    f.allarmi = [];
    const canali = Array.from({ length: 13 }, (_, i) => ({ channel: i + 1, networks: i === 5 ? 2 : i === 10 ? 1 : 0, frames: i === 5 ? 420 : i === 10 ? 60 : 0 }));
    const ctx = window.__studio;
    ctx.client = {
      stato: "collegato", risponde: true, simulato: false, trasporto: { nome: "finto" },
      async richiesta(cmd, args) {
        f.richieste.push({ cmd, args: args ?? null });
        if (cmd === "info") return ctx.info;
        if (f.senzaSentinella && cmd.startsWith("wids.")) throw new ErroreLink("unknown_cmd", "comando sconosciuto");
        if (cmd === "wids.state") {
          return f.attiva ? { active: true, channel: 6, frames: 480, networks: reti, channels: canali, alarms: f.allarmi }
            : { active: false, channel: 0, frames: 0, networks: [], channels: canali.map((c) => ({ ...c, networks: 0, frames: 0 })), alarms: [] };
        }
        if (cmd === "wids.start") {
          if (f.attiva) throw new ErroreLink("busy", "la Sentinella Wi-Fi è già accesa");
          f.attiva = true;
          return { channel: args.channel };
        }
        if (cmd === "wids.stop") { f.attiva = false; return {}; }
        throw new ErroreLink("unknown_cmd", "comando sconosciuto");
      },
      async leggiFile(p) {
        f.richieste.push({ cmd: "leggiFile", args: p });
        if (!(p in f.file)) throw new ErroreLink("io_error", "file non trovato");
        return f.file[p];
      },
      async scriviFile(p, dati) {
        f.richieste.push({ cmd: "scriviFile", args: p });
        f.file[p] = dati;
      },
      async chiudi() {},
    };
    ctx.info = { firmware: "0.7.0", board: "finto", modules: { wifi: "available", ble: "available", ir_tx: "available", usb_hid: "available", rfid2: "missing", rf433: "unverifiable", ir_unit: "unverifiable" } };
    ctx.simulato = false;
    ctx.via = "usb";
    ctx.aggiorna();
    window.__finto = f;
    window.__evento = (ev, dati) => { for (const fn of ctx._eventi.get(ev) || []) fn(dati); };
  });
}

test("Sentinella Wi-Fi: accensione, allarmi, le mie reti, canali e rapporto (Polpo finto)", { skip: salta }, async () => {
  const { pagina, contesto, problemi } = await apriStudio();
  await pagina.click('a[href="#wifi"]');
  await pagina.waitForSelector("#m-wifi:not([hidden])");
  // senza Polpo: cosa serve, e gli attacchi esclusi per scelta
  assert.equal(await statoFunzione(pagina, "wifi.sentinel"), "richiede_hardware");
  assert.equal(await statoFunzione(pagina, "wifi.mine"), "richiede_hardware");
  assert.equal(await statoFunzione(pagina, "wifi.report"), "disponibile");
  assert.equal(await pagina.locator('[data-funzione="wifi.sentinel"] fieldset[disabled]').count(), 1);

  await pagina.evaluate(collegaFinto);
  assert.equal(await statoFunzione(pagina, "wifi.sentinel"), "disponibile");
  assert.equal(await statoFunzione(pagina, "wifi.channels"), "disponibile");

  // le mie reti: il file non c'è ancora; una rete aggiunta a mano e salvata sul Polpo
  await pagina.click(W('button:text-is("Leggi dal Polpo")'));
  await avviso(pagina, "non c'è ancora il file delle tue reti");
  await pagina.fill(W('[aria-label="Nome della rete (SSID)"]'), "Casa");
  await pagina.fill(W('[aria-label="BSSID del router"]'), "zz");
  await pagina.click(W('button:text-is("Aggiungi")'));
  await avviso(pagina, "non è il BSSID di un router");
  await pagina.fill(W('[aria-label="BSSID del router"]'), "02-00-00-00-10-01");
  await pagina.click(W('button:text-is("Aggiungi")'));
  await pagina.waitForSelector(W('[aria-label="Le mie reti"] li[data-ssid="Casa"]'));
  assert.match(await pagina.textContent(W('[aria-label="Le mie reti"]')), /02:00:00:00:10:01/);
  await pagina.click(W('button:text-is("Salva sul Polpo")'));
  await avviso(pagina, "Le mie reti salvate sul Polpo: «Casa» (1 router).");
  const salvato = await pagina.evaluate(() => new TextDecoder().decode(window.__finto.file["/polpo/wifi/mie_reti.json"]));
  assert.deepEqual(JSON.parse(salvato), [{ ssid: "Casa", bssids: ["02:00:00:00:10:01"] }]);

  // accensione sul canale 6, con le mie reti
  await pagina.selectOption(W('[aria-label="Canale da ascoltare"]'), "6");
  await pagina.click(W('button:text-is("Accendi la Sentinella")'));
  await avviso(pagina, "Sentinella accesa: ascolta il canale 6. Le mie reti: «Casa» (1 router).");
  const avvio = await pagina.evaluate(() => window.__finto.richieste.filter((r) => r.cmd === "wids.start"));
  assert.deepEqual(avvio, [{ cmd: "wids.start", args: { channel: 6, mine: [{ ssid: "Casa", bssids: ["02:00:00:00:10:01"] }] } }]);
  await pagina.evaluate(() => window.__evento("wids.stats", { frames: 120, networks: 3, channel: 6 }));
  assert.equal(await pagina.textContent(W('[data-sentinella]')), "Accesa · 120 trame di gestione · 3 reti · canale 6");

  // un allarme dal vivo, una volta sola anche se arriva di nuovo
  const deauth = { type: "deauth", ssid: "Casa", bssid: "02:00:00:00:10:01", channel: 6, count: 25, rssi: -48, t_s: 42 };
  await pagina.evaluate((d) => { window.__finto.allarmi.push(d); window.__evento("wids.alarm", d); window.__evento("wids.alarm", d); }, deauth);
  await avviso(pagina, "Sentinella Wi-Fi: Qualcuno sta buttando giù la rete «Casa»");
  assert.equal(await pagina.locator(W('[aria-label="Allarmi della Sentinella"] li')).count(), 1);
  assert.match(await pagina.textContent(W('[aria-label="Allarmi della Sentinella"] li')), /0:42 dall'accensione · canale 6 · -48 dBm · 25 trame di disconnessione/);

  // «Aggiorna»: reti viste, canali e gli allarmi che il Polpo ricorda (senza doppioni)
  await pagina.evaluate(() => window.__finto.allarmi.push({ type: "twin", ssid: "Casa", bssid: "02:00:00:00:66:01", channel: 6, count: 1, rssi: -41, t_s: 50 }));
  await pagina.click(W('button:text-is("Aggiorna")'));
  await pagina.waitForFunction(() => document.querySelectorAll('#m-wifi [aria-label="Allarmi della Sentinella"] li').length === 2);
  assert.match(await pagina.textContent(W('[aria-label="Allarmi della Sentinella"] li')), /Rete gemella di «Casa» con sicurezza più debole/);
  assert.match(await pagina.textContent(W('[data-funzione="wifi.sentinel"]')), /2 allarmi: 1 attacco di disconnessione, 1 rete gemella\./);
  assert.equal(await pagina.locator(W('[aria-label="Reti viste dalla Sentinella"] li')).count(), 3);
  assert.match(await pagina.textContent(W('[aria-label="Reti viste dalla Sentinella"]')), /\(nascosta\)/);
  assert.match(await pagina.textContent(W('[data-funzione="wifi.channels"] table')), /6 ◀/);
  assert.match(await pagina.textContent(W('[data-funzione="wifi.channels"]')), /canale più libero è il 1 /);
  // «È mia» su un router della rete di casa: entra nelle mie reti
  await pagina.click(W('[aria-label="Reti viste dalla Sentinella"] li[data-bssid="02:00:00:00:66:01"] button'));
  await avviso(pagina, "Aggiunta «Casa» alle mie reti");
  assert.match(await pagina.textContent(W('[aria-label="Le mie reti"]')), /02:00:00:00:66:01/);

  // rapporto in CSV (scaricato) e anteprima del testo
  const [scarico] = await Promise.all([pagina.waitForEvent("download"), pagina.click(W('button:text-is("Salva come CSV")'))]);
  assert.match(scarico.suggestedFilename(), /^sentinella-wifi-\d{8}-\d{4}\.csv$/);
  const csv = fs.readFileSync(await scarico.path(), "utf8").split("\n");
  assert.equal(csv[0], "tempo_s,tempo,tipo,descrizione,ssid,bssid,canale,segnale_dbm,quanti,simulato");
  assert.equal(csv[1], "42,0:42,deauth,Qualcuno sta buttando giù la rete «Casa»,Casa,02:00:00:00:10:01,6,-48,25,no");
  const anteprima = await pagina.textContent(W('[aria-label="Anteprima del rapporto"]'));
  assert.match(anteprima, /Polpo: firmware 0\.7\.0/);
  assert.match(anteprima, /Le mie reti: «Casa» \(2 router\)\./);
  assert.doesNotMatch(anteprima, /SIMULATI/);

  // già accesa sul Polpo: «Accendi» non chiede wids.start una seconda volta
  await pagina.click(W('button:text-is("Accendi la Sentinella")'));
  await avviso(pagina, "La Sentinella era già accesa sul Polpo");
  assert.equal(await pagina.evaluate(() => window.__finto.richieste.filter((r) => r.cmd === "wids.start").length), 1);
  await pagina.click(W('button:text-is("Spegni")'));
  await avviso(pagina, "Sentinella spenta. 2 allarmi");
  assert.equal(await pagina.textContent(W('[data-sentinella]')), "Sentinella spenta.");

  // un firmware più vecchio, senza la Sentinella
  await pagina.evaluate(() => { window.__finto.senzaSentinella = true; });
  await pagina.click(W('button:text-is("Accendi la Sentinella")'));
  await avviso(pagina, "Questo Polpo non ha la Sentinella Wi-Fi: aggiorna il firmware");

  // nell'elenco di tutte le funzioni gli attacchi Wi-Fi sono esclusi per scelta, con il motivo
  await pagina.click('a[href="#funzioni"]');
  await pagina.waitForSelector('#m-funzioni [data-funzione="wifi.attacks"]');
  assert.equal(await pagina.evaluate(() => document.querySelector('#m-funzioni [data-funzione="wifi.attacks"]').dataset.stato), "non_disponibile");
  assert.match(await pagina.textContent('#m-funzioni [data-funzione="wifi.attacks"]'), /Esclusa per scelta/);
  await pagina.click('a[href="#wifi"]');
  const larghezza = await pagina.evaluate(() => document.documentElement.scrollWidth - innerWidth);
  assert.ok(larghezza <= 1, `${larghezza} px oltre il bordo`);
  // nessuna scheda è più larga dello schermo: la tabella dei canali scorre da sola
  const larghe = await pagina.evaluate(() => [...document.querySelectorAll("#m-wifi .st-campo")].filter((f) => f.scrollWidth > f.clientWidth + 1).map((f) => f.closest("[data-funzione]").dataset.funzione));
  assert.deepEqual(larghe, []);
  assert.deepEqual(problemi, []);
  await contesto.close();
});

/** Avvia il Polpo virtuale e accetta il collegamento sul suo schermo, come farebbe una persona. */
async function collegaVirtuale(pagina) {
  await pagina.click("#st-collega");
  await pagina.click("#st-virtuale");
  await pagina.waitForFunction(() => document.getElementById("st-stato").dataset.stato === "attesa_conferma", null, { timeout: 30000 });
  await pagina.waitForTimeout(400);
  await pagina.click('[data-tasto="destra"]');
  await pagina.waitForTimeout(200);
  await pagina.click('[data-tasto="ok"]');
  await pagina.waitForFunction(() => document.getElementById("st-stato").dataset.stato === "collegato", null, { timeout: 10000 });
}

const conWasm = salta || (fs.existsSync(path.join(APP, "simulatore/polpo-sim.wasm")) ? false : "firmware per il browser assente: prova sul Polpo virtuale saltata");

test("Sentinella Wi-Fi sul Polpo virtuale (il firmware vero)", { skip: conWasm }, async (t) => {
  const { pagina, contesto, problemi } = await apriStudio();
  await collegaVirtuale(pagina);
  const prova = await pagina.evaluate(() => window.__studio.richiesta("wids.state").then((d) => ({ ok: true, d }), (e) => ({ ok: false, codice: e.codice, msg: e.message })));
  if (!prova.ok && prova.codice === "unknown_cmd") {
    t.skip("il firmware del Polpo virtuale non ha ancora la Sentinella Wi-Fi (wids.state → unknown_cmd): ricostruisci polpo-sim.wasm dalla 0.7.0");
    await contesto.close();
    return;
  }
  assert.ok(prova.ok, JSON.stringify(prova));
  await pagina.click('a[href="#wifi"]');
  assert.equal(await statoFunzione(pagina, "wifi.sentinel"), "simulato");
  // sul canale 6, quello della rete di casa del mondo simulato
  await pagina.selectOption(W('[aria-label="Canale da ascoltare"]'), "6");
  await pagina.click(W('button:text-is("Accendi la Sentinella")'));
  await avviso(pagina, "Sentinella accesa: ascolta il canale 6.", 15000);
  // le statistiche arrivano ogni 2 s
  await pagina.waitForFunction(() => /trame? di gestione/.test(document.querySelector("#m-wifi [data-sentinella]").textContent), null, { timeout: 15000 });
  assert.match(await pagina.textContent(W("[data-sentinella]")), /\(SIMULATO\)$/);
  // l'aria simulata: prima le reti di sempre, poi una copia aperta della rete di casa
  await pagina.click(W("summary >> text=Prova la Sentinella"));
  await pagina.click(W('button:text-is("Le reti di sempre")'));
  await avviso(pagina, "Aria simulata: le reti del mondo simulato trasmettono i loro beacon. (SIMULATO)");
  await pagina.waitForTimeout(1500);
  await pagina.click(W('button:text-is("Aggiorna")'));
  await avviso(pagina, "Aggiornato (SIMULATO).");
  await pagina.waitForSelector(W('[aria-label="Reti viste dalla Sentinella"] li[data-bssid]'), { timeout: 15000 });
  assert.equal(await pagina.locator(W('[data-funzione="wifi.channels"] tbody tr')).count(), 13);
  assert.match(await pagina.textContent(W('[data-funzione="wifi.channels"] table')), /6 ◀/);
  const casa = await pagina.evaluate(() => document.querySelector('#m-wifi [aria-label="Reti viste dalla Sentinella"] li[data-bssid] strong').textContent);
  await pagina.click(W('button:text-is("Rete gemella aperta")'));
  await pagina.waitForSelector(W('[aria-label="Allarmi della Sentinella"] li[data-tipo="twin"]'), { timeout: 20000 });
  const gemella = await pagina.textContent(W('[aria-label="Allarmi della Sentinella"] li[data-tipo="twin"]'));
  assert.ok(gemella.includes(`Rete gemella di «${casa}» con sicurezza più debole`), gemella);
  assert.match(gemella, /Simulato/);
  await pagina.click(W('button:text-is("Disconnessioni forzate")'));
  await pagina.waitForSelector(W('[aria-label="Allarmi della Sentinella"] li[data-tipo="deauth"]'), { timeout: 20000 });
  assert.ok((await pagina.textContent(W('[aria-label="Allarmi della Sentinella"] li[data-tipo="deauth"]'))).includes(`Qualcuno sta buttando giù la rete «${casa}»`));
  await pagina.click(W('button:text-is("Spegni")'));
  await avviso(pagina, "Sentinella spenta.");
  const st = await pagina.evaluate(() => window.__studio.richiesta("wids.state"));
  assert.equal(st.active, false);
  assert.deepEqual(problemi, []);
  await contesto.close();
});
