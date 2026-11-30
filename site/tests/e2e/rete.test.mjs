// Rete del Polpo (0.8.0) in Polpo Studio nell'app (pagine di site/build.py --app), con lo schermo di un telefono.
// Prima con un Polpo finto (risposte scritte qui, come da studio/docs/PROTOCOLLO_POLPO_LINK.md, «Rete e strumenti di
// rete»), poi con il Polpo virtuale, cioè il firmware vero compilato per il browser: se quel firmware non ha ancora gli
// strumenti di rete (net.saved → unknown_cmd) la seconda prova si salta, e lo dice. Si eseguono solo se APP_DIR indica
// la cartella costruita.
import test, { before, after } from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { chromium, devices, servi } from "./aiuto.mjs";

const APP = process.env.APP_DIR ? path.resolve(process.env.APP_DIR) : "";
const salta = APP && fs.existsSync(path.join(APP, "studio/index.html")) ? false : "APP_DIR non indicata: prove della Rete saltate";
const SEGRETA = "Segreta-di-prova-42"; // una password inventata: non deve restare da nessuna parte nella pagina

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
  pagina.on("dialog", (d) => d.accept());
  await pagina.goto(server.base + "studio/", { waitUntil: "networkidle" });
  return { pagina, contesto, problemi };
}

const statoFunzione = (p, id) => p.evaluate((x) => document.querySelector(`#st-moduli [data-funzione="${x}"]`)?.dataset.stato, id);
const avviso = (p, testo, timeout = 10000) => p.waitForFunction((t) => document.getElementById("st-avviso").textContent.includes(t), testo, { timeout });
const N = (sel) => `#m-rete ${sel}`;

/**
 * Un Polpo finto collegato «via USB»: risponde ai comandi net.* e ui.profile come il firmware 0.8.0 (secondo il
 * contratto), con una piccola rete di casa, e registra le richieste in window.__finto.
 */
function collegaFinto() {
  return import(new URL("../assets/js/studio/link/client.js", document.baseURI).href).then(({ ErroreLink }) => {
    const f = { richieste: [], salvate: [], collegata: "", sentinella: false, vecchio: false, profilo: "tutto" };
    const ARIA = {
      Casa: { ip: "192.168.1.42", gateway: "192.168.1.1", bssid: "02:00:00:00:10:01", channel: 6, rssi: -48 },
      Bar: { ip: "172.20.4.57", gateway: "172.20.4.1", bssid: "02:00:00:00:10:05", channel: 1, rssi: -66 },
    };
    const LAN = [
      { ip: "192.168.1.1", mac: "02:00:00:00:A0:01", name: "", services: ["_http._tcp"], porte: [[53, "dns"], [80, "http"]] },
      { ip: "192.168.1.20", mac: "02:00:00:00:A0:20", name: "Stampante-HP", services: ["_ipp._tcp", "_pdl-datastream._tcp"], porte: [[631, "ipp"], [9100, "jetdirect"]] },
      { ip: "192.168.1.30", mac: "02:00:00:00:A0:30", name: "TV-Salotto", services: ["_googlecast._tcp"], porte: [[8443, "https-alt"]] },
    ];
    const salvata = (s) => f.salvate.find((n) => n.ssid === s);
    const informazioni = () => {
      const n = f.collegata && salvata(f.collegata), a = f.collegata && ARIA[f.collegata];
      if (!n || !a) return { connected: false, ssid: "", bssid: "", channel: 0, rssi: 0, ip: "", mask: "", gateway: "", dns: [], mac: "02:00:00:00:42:42", mine: false };
      return { connected: true, ssid: n.ssid, bssid: a.bssid, channel: a.channel, rssi: a.rssi, ip: a.ip, mask: "255.255.255.0", gateway: a.gateway, dns: [a.gateway], mac: "02:00:00:00:42:42", mine: n.mine };
    };
    const regole = (ip) => {
      const i = informazioni();
      if (!i.connected) throw new ErroreLink("denied", "il Polpo non è collegato a nessuna rete");
      if (!i.mine) throw new ErroreLink("denied", `la rete «${i.ssid}» non è salvata come tua`);
      if (ip && !ip.startsWith("192.168.")) throw new ErroreLink("denied", "indirizzo pubblico: solo i dispositivi della tua rete privata");
      if (ip && !ip.startsWith("192.168.1.")) throw new ErroreLink("denied", `${ip} è fuori dal /24 del Polpo`);
    };
    const ctx = window.__studio;
    ctx.client = {
      stato: "collegato", risponde: true, simulato: false, trasporto: { nome: "finto" },
      async richiesta(cmd, args) {
        // la password si annota solo come «c'era»: la prova controlla che sia stata inviata, una volta
        f.richieste.push({ cmd, args: args ?? null });
        if (cmd === "info") return ctx.info;
        if (f.vecchio && (cmd.startsWith("net.") || cmd === "ui.profile")) throw new ErroreLink("unknown_cmd", "comando sconosciuto");
        if (cmd === "wids.state") return { active: f.sentinella, channel: 0, frames: 0, networks: [], channels: [], alarms: [] };
        if (cmd === "net.saved") return { networks: f.salvate.map((n) => ({ ssid: n.ssid, mine: n.mine })) };
        if (cmd === "net.save") {
          const n = salvata(args.ssid);
          if (n) Object.assign(n, args); else f.salvate.push({ ...args });
          return { ssid: args.ssid, mine: args.mine };
        }
        if (cmd === "net.forget") { f.salvate = f.salvate.filter((n) => n.ssid !== args.ssid); if (f.collegata === args.ssid) f.collegata = ""; return {}; }
        if (cmd === "net.connect") {
          if (f.sentinella) throw new ErroreLink("busy", "la Sentinella Wi-Fi sta ascoltando");
          if (!salvata(args.ssid)) throw new ErroreLink("io_error", "rete non salvata sul Polpo");
          f.collegata = args.ssid;
          return informazioni();
        }
        if (cmd === "net.disconnect") { f.collegata = ""; return {}; }
        if (cmd === "net.info") return informazioni();
        if (cmd === "net.discover") { regole(); return { devices: LAN.map(({ porte, ...d }) => d) }; }
        if (cmd === "net.ports") {
          regole(args.ip);
          const d = LAN.find((x) => x.ip === args.ip);
          return { ip: args.ip, open: (d ? d.porte : []).map(([port, service]) => ({ port, service })) };
        }
        if (cmd === "net.ping") {
          if (!f.collegata) throw new ErroreLink("io_error", "il Polpo non è collegato a nessuna rete");
          const replies = Array.from({ length: args.count }, (_, k) => ({ seq: k + 1, ms: k === 2 ? null : 20 + k }));
          return { ip: "203.0.113.10", replies, lost: 1, min: 20, avg: 21, max: 23 };
        }
        if (cmd === "net.dns") {
          if (args.name === "esempio.it") return { addresses: ["203.0.113.10"] };
          throw new ErroreLink("io_error", "nome non trovato (DNS)");
        }
        if (cmd === "ui.profile") {
          if (args && "profile" in args) f.profilo = args.profile;
          return { profile: f.profilo, profiles: ["tutto", "radio", "rete", "casa"] };
        }
        throw new ErroreLink("unknown_cmd", "comando sconosciuto");
      },
      async chiudi() {},
    };
    ctx.info = { firmware: "0.8.0", board: "finto", modules: { wifi: "available", ble: "available", ir_tx: "available", usb_hid: "available", rfid2: "missing", rf433: "unverifiable", ir_unit: "unverifiable" } };
    ctx.simulato = false;
    ctx.via = "usb";
    ctx.aggiorna();
    window.__finto = f;
  });
}

/** Dove la password inventata potrebbe essere rimasta nella pagina (le richieste del Polpo finto escluse). */
const dovePassword = (p) => p.evaluate((pw) => {
  const posti = [];
  if (document.body.innerText.includes(pw)) posti.push("testo della pagina");
  for (const i of document.querySelectorAll("input, textarea")) if (i.value.includes(pw)) posti.push(`campo ${i.getAttribute("aria-label")}`);
  for (let k = 0; k < localStorage.length; k++) if (localStorage.getItem(localStorage.key(k)).includes(pw)) posti.push("localStorage");
  for (let k = 0; k < sessionStorage.length; k++) if (sessionStorage.getItem(sessionStorage.key(k)).includes(pw)) posti.push("sessionStorage");
  if (window.__studio.registro.voci.some((v) => v.message.includes(pw))) posti.push("registro delle attività");
  return posti;
}, SEGRETA);

test("Rete: reti salvate, informazioni, dispositivi, porte, ping, DNS, rapporto e profilo (Polpo finto)", { skip: salta }, async () => {
  const { pagina, contesto, problemi } = await apriStudio();
  await pagina.click('a[href="#rete"]');
  await pagina.waitForSelector("#m-rete:not([hidden])");
  // senza Polpo: cosa serve; nell'elenco di tutte le funzioni gli attacchi sono esclusi per scelta
  assert.equal(await statoFunzione(pagina, "net.connect"), "richiede_hardware");
  assert.equal(await statoFunzione(pagina, "net.discover"), "richiede_hardware");
  assert.equal(await pagina.locator('[data-funzione="net.connect"] fieldset[disabled]').count(), 1);

  await pagina.evaluate(collegaFinto);
  for (const id of ["net.connect", "net.info", "net.discover", "net.ports", "net.ping", "net.dns", "net.signal"]) assert.equal(await statoFunzione(pagina, id), "disponibile", id);
  assert.match(await pagina.textContent(N('[data-funzione="net.signal"]')), /si usa sullo schermo del Polpo/);

  // nessuna rete salvata; una password troppo corta non parte
  await pagina.click(N('[data-funzione="net.connect"] button:text-is("Aggiorna")'));
  await avviso(pagina, "Reti salvate sul Polpo: nessuna.");
  await pagina.fill(N('[aria-label="Nome della rete (SSID)"]'), "Casa");
  await pagina.fill(N('[aria-label="Password della rete"]'), "corta");
  await pagina.click(N('button:text-is("Salva sul Polpo")'));
  await avviso(pagina, "La password è più corta di 8 caratteri");
  assert.equal(await pagina.evaluate(() => window.__finto.richieste.filter((r) => r.cmd === "net.save").length), 0);
  // la rete di casa, tua: la password parte una volta sola e il campo si svuota
  assert.equal(await pagina.getAttribute(N('[aria-label="Password della rete"]'), "type"), "password");
  await pagina.fill(N('[aria-label="Password della rete"]'), SEGRETA);
  await pagina.check(N('[aria-label="Mostra la password"]'));
  assert.equal(await pagina.getAttribute(N('[aria-label="Password della rete"]'), "type"), "text");
  await pagina.check(N('[aria-label="È una rete mia"]'));
  await pagina.click(N('button:text-is("Salva sul Polpo")'));
  await avviso(pagina, "Rete «Casa» salvata sul Polpo come tua.");
  assert.equal(await pagina.inputValue(N('[aria-label="Password della rete"]')), "");
  assert.equal(await pagina.getAttribute(N('[aria-label="Password della rete"]'), "type"), "password");
  const salvataggi = await pagina.evaluate(() => window.__finto.richieste.filter((r) => r.cmd === "net.save").map((r) => r.args));
  assert.deepEqual(salvataggi, [{ ssid: "Casa", password: SEGRETA, mine: true }]);
  await pagina.waitForSelector(N('[aria-label="Reti salvate sul Polpo"] li[data-ssid="Casa"]'));
  assert.match(await pagina.textContent(N('li[data-ssid="Casa"]')), /· tua/);
  // il bar: aperto, non tuo
  await pagina.fill(N('[aria-label="Nome della rete (SSID)"]'), "Bar");
  await pagina.click(N('button:text-is("Salva sul Polpo")'));
  await avviso(pagina, "Rete «Bar» salvata sul Polpo.");
  await pagina.waitForSelector(N('li[data-ssid="Bar"]'));

  // collegato al bar: i dispositivi non si cercano, e si spiega perché
  await pagina.click(N('li[data-ssid="Bar"] button:text-is("Collega")'));
  await avviso(pagina, "Collegato a «Bar»: indirizzo 172.20.4.57.");
  assert.match(await pagina.textContent(N('[data-funzione="net.info"]')), /Dispositivi e porte: no, perché la rete «Bar» non è salvata come tua/);
  await pagina.click(N('button:text-is("Cerca i dispositivi della mia rete")'));
  await avviso(pagina, "Il Polpo non lo fa: la rete «Bar» non è salvata come tua.");
  assert.match(await pagina.textContent("#st-avviso"), /«È una rete mia»/);

  // la casa: informazioni, dispositivi e porte della stampante
  await pagina.click(N('li[data-ssid="Casa"] button:text-is("Collega")'));
  await avviso(pagina, "Collegato a «Casa»: indirizzo 192.168.1.42.");
  assert.match(await pagina.textContent(N('li[data-ssid="Casa"]')), /collegato/);
  assert.equal(await pagina.getAttribute(N("[data-rete]"), "data-rete"), "collegato");
  const tabellaInfo = await pagina.textContent(N('[data-funzione="net.info"] table'));
  assert.match(tabellaInfo, /Segnale-48 dBm \(ottimo\)/);
  assert.match(tabellaInfo, /Sottorete192\.168\.1\.0\/24 · privata/);
  assert.match(await pagina.textContent(N('[data-funzione="net.info"]')), /si può cercare in 192\.168\.1\.1–254/);
  await pagina.click(N('button:text-is("Cerca i dispositivi della mia rete")'));
  await avviso(pagina, "Dispositivi trovati sulla tua rete: 3.");
  assert.match(await pagina.textContent(N('li[data-ip="192.168.1.1"]')), /\(senza nome\) · router/);
  assert.match(await pagina.textContent(N('li[data-ip="192.168.1.20"]')), /Stampante-HP · stampante.*Stampa \(IPP\), Stampa diretta/s);
  await pagina.click(N('li[data-ip="192.168.1.20"] button:text-is("Porte")'));
  await avviso(pagina, "Su 192.168.1.20 sono aperte 2 delle 20 porte comuni: 631 (IPP), 9100 (JetDirect).");
  assert.equal(await pagina.locator(N('[data-funzione="net.ports"] tbody tr')).count(), 2);
  // un indirizzo pubblico: il Polpo rifiuta, si spiega
  await pagina.fill(N('[aria-label="Indirizzo IP del dispositivo"]'), "8.8.8.8");
  await pagina.click(N('button:text-is("Controlla le porte")'));
  await avviso(pagina, "Il Polpo non lo fa: indirizzo pubblico");
  assert.match(await pagina.textContent("#st-avviso"), /rete privata \(10\.x, 172\.16–31\.x, 192\.168\.x\)/);
  await pagina.fill(N('[aria-label="Indirizzo IP del dispositivo"]'), "192.168.1");
  await pagina.click(N('button:text-is("Controlla le porte")'));
  await avviso(pagina, "Scrivi l'indirizzo IP di un dispositivo");

  // ping con una risposta persa, DNS
  await pagina.fill(N('[aria-label="Indirizzo o nome da raggiungere"]'), "Esempio.IT");
  await pagina.click(N('button:text-is("Ping")'));
  await avviso(pagina, "3 risposte su 4 da esempio.it (203.0.113.10) · perse 1 (25%) · minimo 20 ms · medio 21,3 ms · massimo 23 ms");
  assert.equal(await pagina.textContent(N('[aria-label="Il ping in una riga"]')), "▁▃×█");
  assert.match(await pagina.getAttribute(N("canvas.st-grafico"), "aria-label"), /3: persa/);
  assert.deepEqual(await pagina.evaluate(() => window.__finto.richieste.filter((r) => r.cmd === "net.ping").map((r) => r.args)), [{ host: "esempio.it", count: 4 }]);
  await pagina.fill(N('[aria-label="Indirizzo o nome da raggiungere"]'), "1.2.3");
  await pagina.click(N('button:text-is("Ping")'));
  await avviso(pagina, "Indirizzo IP non valido");
  await pagina.fill(N('[aria-label="Nome da cercare"]'), "esempio.it");
  await pagina.click(N('[data-funzione="net.dns"] button:text-is("Cerca")'));
  await avviso(pagina, "esempio.it → 203.0.113.10");
  await pagina.fill(N('[aria-label="Nome da cercare"]'), "nessuno.example");
  await pagina.click(N('[data-funzione="net.dns"] button:text-is("Cerca")'));
  await avviso(pagina, "Nome non trovato (DNS).");

  // rapporto: scaricato come testo, senza password
  const [scarico] = await Promise.all([pagina.waitForEvent("download"), pagina.click(N('button:text-is("Salva come testo")'))]);
  assert.match(scarico.suggestedFilename(), /^rete-\d{8}-\d{4}\.txt$/);
  const rapporto = fs.readFileSync(await scarico.path(), "utf8");
  assert.match(rapporto, /Rete: «Casa» \(tua\) · sottorete 192\.168\.1\.0\/24 · router 192\.168\.1\.1 · Polpo 192\.168\.1\.42/);
  assert.match(rapporto, /Stampante-HP \(stampante\)\n {3}Servizi: Stampa \(IPP\), Stampa diretta · MAC 02:00:00:00:A0:20\n {3}Porte aperte: 631 \(IPP\), 9100 \(JetDirect\)/);
  assert.match(rapporto, /Ping: 3 risposte su 4/);
  assert.ok(!rapporto.includes(SEGRETA));
  assert.doesNotMatch(rapporto, /SIMULATI/);

  // la Sentinella accesa: il collegamento non si chiede nemmeno, si spiega perché
  await pagina.evaluate(() => { window.__finto.sentinella = true; });
  const prima = await pagina.evaluate(() => window.__finto.richieste.filter((r) => r.cmd === "net.connect").length);
  await pagina.click(N('li[data-ssid="Casa"] button:text-is("Collega")'));
  await avviso(pagina, "spegni la Sentinella (modulo Sentinella Wi-Fi)");
  assert.equal(await pagina.evaluate(() => window.__finto.richieste.filter((r) => r.cmd === "net.connect").length), prima);
  await pagina.evaluate(() => { window.__finto.sentinella = false; });
  // dimenticare (con conferma)
  await pagina.click(N('li[data-ssid="Bar"] button:text-is("Dimentica")'));
  await avviso(pagina, "Rete «Bar» dimenticata dal Polpo.");
  assert.equal(await pagina.locator(N('li[data-ssid="Bar"]')).count(), 0);

  // il profilo della Home, dal modulo Polpo
  await pagina.click('a[href="#polpo"]');
  await pagina.click('[data-funzione="polpo.profile"] button:text-is("Leggi il profilo in uso")');
  await avviso(pagina, "Profilo della Home: Tutto.");
  await pagina.selectOption('[aria-label="Profilo della Home"]', "radio");
  assert.match(await pagina.textContent('[data-funzione="polpo.profile"]'), /Radio: Infrarossi, Radio 433 MHz, NFC, GPIO e I2C, Script; sempre File, Diagnostica, Impostazioni e Info\./);
  await pagina.click('[data-funzione="polpo.profile"] button:text-is("Usa questo profilo")');
  await avviso(pagina, "La Home del Polpo ora usa il profilo Radio.");
  assert.equal(await pagina.evaluate(() => window.__finto.profilo), "radio");

  // un firmware più vecchio, senza gli strumenti di rete
  await pagina.evaluate(() => { window.__finto.vecchio = true; });
  await pagina.click('a[href="#rete"]');
  await pagina.click(N('[data-funzione="net.info"] button:text-is("Aggiorna")'));
  await avviso(pagina, "Questo Polpo non ha gli strumenti di rete: aggiorna il firmware alla 0.8.0 o più recente.");

  // la password non è rimasta da nessuna parte
  assert.deepEqual(await dovePassword(pagina), []);
  // nell'elenco di tutte le funzioni gli attacchi sono esclusi per scelta, con il motivo
  await pagina.click('a[href="#funzioni"]');
  await pagina.waitForSelector('#m-funzioni [data-funzione="net.attacks"]');
  assert.equal(await pagina.evaluate(() => document.querySelector('#m-funzioni [data-funzione="net.attacks"]').dataset.stato), "non_disponibile");
  assert.match(await pagina.textContent('#m-funzioni [data-funzione="net.attacks"]'), /Prove di password.*Esclusa per scelta/s);
  await pagina.click('a[href="#rete"]');
  const larghezza = await pagina.evaluate(() => document.documentElement.scrollWidth - innerWidth);
  assert.ok(larghezza <= 1, `${larghezza} px oltre il bordo`);
  const larghe = await pagina.evaluate(() => [...document.querySelectorAll("#m-rete .st-campo")].filter((f) => f.scrollWidth > f.clientWidth + 1).map((f) => f.closest("[data-funzione]").dataset.funzione));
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

test("Rete sul Polpo virtuale (il firmware vero)", { skip: conWasm }, async (t) => {
  const { pagina, contesto, problemi } = await apriStudio();
  await collegaVirtuale(pagina);
  const prova = await pagina.evaluate(() => window.__studio.richiesta("net.saved").then((d) => ({ ok: true, d }), (e) => ({ ok: false, codice: e.codice, msg: e.message })));
  if (!prova.ok && prova.codice === "unknown_cmd") {
    t.skip("il firmware del Polpo virtuale non ha ancora gli strumenti di rete (net.saved → unknown_cmd): ricostruisci polpo-sim.wasm dalla 0.8.0");
    await contesto.close();
    return;
  }
  assert.ok(prova.ok, JSON.stringify(prova));
  assert.ok(Array.isArray(prova.d.networks), JSON.stringify(prova.d));
  for (const n of prova.d.networks) assert.ok(!("password" in n), "net.saved non deve restituire password");
  await pagina.click('a[href="#rete"]');
  assert.equal(await statoFunzione(pagina, "net.connect"), "simulato");
  // le reti salvate e le informazioni, come le dà il firmware simulato
  await pagina.click(N('[data-funzione="net.connect"] button:text-is("Aggiorna")'));
  await avviso(pagina, "Reti salvate sul Polpo:");
  await pagina.click(N('[data-funzione="net.info"] button:text-is("Aggiorna")'));
  await avviso(pagina, "Informazioni aggiornate (SIMULATO).");
  await pagina.waitForSelector(N('[data-funzione="net.info"] table'));
  assert.match(await pagina.textContent(N('[data-funzione="net.info"] table')), /Stato/);
  // il profilo della Home
  const profilo = await pagina.evaluate(() => window.__studio.richiesta("ui.profile").then((d) => d, (e) => ({ errore: e.codice })));
  assert.ok(["tutto", "radio", "rete", "casa"].includes(profilo.profile), JSON.stringify(profilo));
  assert.deepEqual(problemi, []);
  await contesto.close();
});
