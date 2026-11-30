// Polpo Studio nell'app con il Polpo via Bluetooth (Polpo Link sul servizio GATT del Polpo, dalla 0.6): ricerca,
// abbinamento con il codice mostrato sul Polpo, conferma sul suo schermo, comandi, righe a pezzi alla MTU,
// scollegamento dal telefono e dal Polpo. Il telefono e il Polpo sono quelli finti di nativo_finto.mjs, con le regole
// dell'app vera (android/app/src/main/java/io/github/francesco209177/polpo/LinkBle.kt). Si eseguono solo se APP_DIR
// indica la cartella costruita.
import test, { before, after } from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { chromium, devices, servi } from "./aiuto.mjs";
import { nativoFinto, USB_ESEMPI } from "./nativo_finto.mjs";

const APP = process.env.APP_DIR ? path.resolve(process.env.APP_DIR) : "";
const salta = APP && fs.existsSync(path.join(APP, "studio/index.html")) ? false : "APP_DIR non indicata: prove del Polpo via Bluetooth saltate";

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

async function apriStudio(opzioni = {}) {
  const contesto = await browser.newContext({ ...devices["Pixel 7"], reducedMotion: "reduce" });
  await contesto.addInitScript(nativoFinto, { radice: server.base, durataRicercaMs: 200, ...opzioni });
  const pagina = await contesto.newPage();
  const problemi = [];
  pagina.on("console", (m) => { if (m.type() === "error") problemi.push("console: " + m.text()); });
  pagina.on("pageerror", (e) => problemi.push("errore: " + e));
  pagina.on("request", (r) => { if (!r.url().startsWith(new URL(server.base).origin)) problemi.push("richiesta esterna: " + r.url()); });
  pagina.on("dialog", (d) => d.accept());
  await pagina.goto(server.base + "studio/", { waitUntil: "networkidle" });
  return { pagina, contesto, problemi };
}

const finto = (p, fn) => p.evaluate(fn);
const avviso = (p, re, timeout = 10000) => p.waitForSelector(`#st-avviso >> text=${re}`, { timeout });
const stato = (p) => p.evaluate(() => document.getElementById("st-stato").dataset.stato);
const aspettaStato = (p, s, timeout = 10000) =>
  p.waitForFunction((x) => document.getElementById("st-stato").dataset.stato === x, s, { timeout });
const voce = (addr) => `#st-ble li[data-addr="${addr}"]`;
const POLPO = "24:0A:C4:12:1A:2B";
const comandi = (righe) => righe.map((r) => JSON.parse(r).cmd);

async function cerca(pagina) {
  if (await pagina.isHidden("#st-scelta")) await pagina.click("#st-collega");
  await pagina.click("#st-ble-cerca");
  await pagina.waitForFunction(() => !document.getElementById("st-ble-cerca").disabled);
}

/** Le chiamate al ponte: nessuna scrittura Bluetooth se non le righe di Polpo Link (e nessun metodo ble* scrive). */
async function soloRigheDiPolpoLink(pagina) {
  const nomi = await finto(pagina, () => window.__nativoFinto.chiamate.map((c) => c[0]));
  assert.equal(nomi.filter((n) => n.startsWith("ble") && /scriv/i.test(n)).length, 0);
  assert.ok(nomi.filter((n) => /scriv/i.test(n)).every((n) => n === "linkBleScrivi"), nomi.join(", "));
  return nomi;
}

test("Polpo via Bluetooth: ricerca, abbinamento con il codice del Polpo, conferma sul suo schermo, comandi e Scollega", { skip: salta }, async () => {
  const { pagina, contesto, problemi } = await apriStudio();
  assert.match(await pagina.textContent("#st-scelta"), /Impostazioni › Polpo via Bluetooth/);
  await cerca(pagina);
  await avviso(pagina, "/^Un Polpo trovato via Bluetooth/");
  assert.match(await pagina.textContent(voce(POLPO)), /^Polpo-1A2B · segnale ottimo \(-58 dBm\) · abbinato: no/);
  assert.deepEqual(await finto(pagina, () => window.__nativoFinto.chiamate.find((c) => c[0] === "linkBleCerca")), ["linkBleCerca", 4000]);

  await pagina.click(`${voce(POLPO)} button:text-is('Collega')`);
  // la prima volta Android mostra la sua finestra per il codice; poi il Polpo chiede conferma sul suo schermo
  await aspettaStato(pagina, "attesa_conferma");
  assert.match(await pagina.textContent("#st-stato"), /^Polpo vero «Polpo-1A2B» via Bluetooth: accetta il collegamento sullo schermo del Polpo/);
  await aspettaStato(pagina, "collegato");
  assert.match(await pagina.textContent("#st-stato"), /^Collegato via Bluetooth al Polpo vero «Polpo-1A2B» · firmware 0\.6\.0/);
  await avviso(pagina, "/^Collegato via Bluetooth\\./");
  let lb = await finto(pagina, () => window.__nativoFinto.linkBle);
  assert.deepEqual(lb.finestre, [POLPO]);
  assert.deepEqual(lb.abbinati, [POLPO]);
  assert.equal(lb.mtu, 247);
  assert.equal(lb.sessione, true);
  // come sul cavo: prima ping (c'è un Polpo?), poi hello con il nome del programma
  assert.deepEqual(comandi(lb.righe.slice(0, 2)), ["ping", "hello"]);
  assert.equal(JSON.parse(lb.righe[1]).args.client, "Polpo Studio (telefono)");
  assert.equal(JSON.parse(lb.mandate.find((r) => JSON.parse(r).id === JSON.parse(lb.righe[1]).id)).data.via, "ble");
  assert.equal(await pagina.evaluate(() => window.__studio.via), "bluetooth");

  // un comando e la risposta (più lunga di una notifica: arriva a pezzi e si riunisce)
  await pagina.click("text=Leggi le informazioni");
  await pagina.waitForSelector('[data-funzione="polpo.info"] table');
  assert.match(await pagina.textContent('[data-funzione="polpo.info"] table'), /M5Stack Cardputer/);
  assert.notEqual(await pagina.getAttribute('[data-funzione="polpo.info"]', "data-stato"), "simulato");
  lb = await finto(pagina, () => window.__nativoFinto.linkBle);
  assert.ok(lb.mandate.some((r) => r.length + 1 > 244), "una risposta più lunga di MTU − 3");

  // una riga lunga verso il Polpo: pezzi di al massimo MTU − 3 = 244 byte, uno alla volta, riuniti identici
  await pagina.evaluate(() => window.__studio.client.scriviFile("/polpo/note/prova.txt", new TextEncoder().encode("polpo ".repeat(120))));
  lb = await finto(pagina, () => window.__nativoFinto.linkBle);
  assert.equal(lb.file["/polpo/note/prova.txt"], "polpo ".repeat(120));
  const lunghezze = await finto(pagina, () => window.__nativoFinto.linkBle.pezzi.map((p) => p.length));
  assert.ok(lunghezze.every((n) => n > 0 && n <= 244), lunghezze.join(","));
  assert.ok(lunghezze.filter((n) => n === 244).length >= 3, "la riga di fs.write è spezzata");
  // una chiamata per riga, ognuna con il suo «\n»; il Polpo le ha riunite identiche (un ping può essere ancora in viaggio)
  const { scritture, righe } = await finto(pagina, () => ({
    scritture: window.__nativoFinto.chiamate.filter((c) => c[0] === "linkBleScrivi").map((c) => atob(c[1])),
    righe: [...window.__nativoFinto.linkBle.righe],
  }));
  assert.ok(scritture.every((s) => s.endsWith("\n") && s.indexOf("\n") === s.length - 1));
  assert.deepEqual(scritture.slice(0, righe.length).map((s) => s.slice(0, -1)), righe);
  assert.ok(scritture.length - righe.length <= 1);

  // Scollega dal telefono: bye al Polpo, poi il collegamento si chiude
  await pagina.click("#st-scollega");
  await aspettaStato(pagina, "chiuso");
  assert.equal(await pagina.textContent("#st-stato"), "Nessun Polpo collegato.");
  lb = await finto(pagina, () => window.__nativoFinto.linkBle);
  assert.equal(comandi(lb.righe).at(-1), "bye");
  assert.equal(lb.aperto, null);
  assert.equal(lb.sessione, false);
  const nomi = await soloRigheDiPolpoLink(pagina);
  assert.ok(nomi.includes("linkBleChiudi"));
  assert.ok(!nomi.some((n) => n.startsWith("ble")), "il Bluetooth generico non c'entra");
  assert.equal(await pagina.evaluate(() => PolpoNativo.linkBleScrivi(btoa("{}\n"))), false);
  assert.deepEqual(problemi, []);
  await contesto.close();
});

test("Polpo via Bluetooth: già abbinato, MTU 23, il Polpo chiude la sessione, poi si allontana; il cavo OTG resta libero", { skip: salta }, async () => {
  const { pagina, contesto, problemi } = await apriStudio({
    mtuBle: 23,
    usb: [USB_ESEMPI.ch340],
    polpiBle: [
      { nome: "Polpo-77C0", addr: "24:0A:C4:99:77:C0", rssi: -80, abbinato: true },
      { nome: "Polpo-1A2B", addr: POLPO, rssi: -66, abbinato: false },
    ],
  });
  await cerca(pagina);
  await avviso(pagina, "/^2 Polpo trovati via Bluetooth/");
  // i più vicini per primi
  assert.deepEqual(await pagina.$$eval("#st-ble li", (v) => v.map((x) => x.dataset.addr)), [POLPO, "24:0A:C4:99:77:C0"]);
  assert.match(await pagina.textContent(voce("24:0A:C4:99:77:C0")), /segnale debole \(-80 dBm\) · abbinato: sì/);
  await pagina.click(`${voce("24:0A:C4:99:77:C0")} button:text-is('Collega')`);
  await aspettaStato(pagina, "collegato");
  const lb = await finto(pagina, () => window.__nativoFinto.linkBle);
  assert.deepEqual(lb.finestre, [], "già abbinato: nessuna finestra di Android");
  assert.equal(lb.mtu, 23);
  const lunghezze = await finto(pagina, () => window.__nativoFinto.linkBle.pezzi.map((p) => p.length));
  assert.ok(lunghezze.every((n) => n <= 20), lunghezze.join(","));
  assert.ok(lunghezze.filter((n) => n === 20).length >= 2, "hello va in più pezzi");

  // il cavo OTG è libero: la console seriale si apre anche con il Polpo collegato via Bluetooth
  await pagina.click('a[href="#gpio"]');
  await pagina.locator('[data-funzione="gpio.console"]').locator("button:text-is('Apri')").click();
  await avviso(pagina, "/^Console aperta su/");
  await pagina.locator('[data-funzione="gpio.console"]').locator("button:text-is('Chiudi')").click();
  await pagina.click('a[href="#polpo"]');

  // il Polpo chiude la sessione dal suo schermo: il Bluetooth resta aperto, «Ricollega» chiede di nuovo
  await finto(pagina, () => window.__nativoFinto.chiudiSessioneBle());
  await aspettaStato(pagina, "aperto");
  await avviso(pagina, "/Il Polpo ha chiuso il collegamento/");
  assert.match(await pagina.textContent("#st-stato"), /via Bluetooth: Bluetooth aperto, collegamento non attivo/);
  assert.equal(await pagina.textContent("#st-collega"), "Ricollega");
  await pagina.click("#st-collega");
  await aspettaStato(pagina, "collegato");

  // il Polpo si spegne o si allontana: link.chiuso «scollegato»
  await finto(pagina, () => window.__nativoFinto.scollegaLinkBle());
  await aspettaStato(pagina, "chiuso");
  await avviso(pagina, "/Il Polpo via Bluetooth si è scollegato/");
  assert.equal(await pagina.textContent("#st-stato"), "Nessun Polpo collegato.");
  assert.ok(await pagina.evaluate(() => window.__studio.registro.voci.some((v) => v.message === "Collegamento chiuso: scollegato.")));
  assert.equal(await pagina.evaluate(() => PolpoNativo.linkBleScrivi(btoa("{}\n"))), false);
  await soloRigheDiPolpoLink(pagina);
  assert.deepEqual(problemi, []);
  await contesto.close();
});

test("Polpo via Bluetooth: permesso negato e Bluetooth spento, con il messaggio dell'app", { skip: salta }, async () => {
  const negato = await apriStudio({ blePermesso: false });
  await cerca(negato.pagina);
  await avviso(negato.pagina, "/^Permesso negato: senza «Dispositivi nelle vicinanze»/");
  assert.match(await negato.pagina.textContent("#st-ble"), /Permesso negato/);
  // anche collegarsi a un Polpo già noto chiede lo stesso permesso
  await negato.pagina.evaluate((a) => PolpoNativo.linkBleApri(a), POLPO);
  await negato.pagina.waitForFunction(() => window.__nativoFinto.eventi.some((e) => e.tipo === "link.errore"));
  assert.match((await finto(negato.pagina, () => window.__nativoFinto.eventi.find((e) => e.tipo === "link.errore"))).messaggio, /^Permesso negato/);
  assert.deepEqual(negato.problemi, []);
  await negato.contesto.close();

  const spento = await apriStudio({ bluetooth: "spento" });
  await cerca(spento.pagina);
  await avviso(spento.pagina, "/^Il Bluetooth è spento: accendilo/");
  assert.deepEqual(spento.problemi, []);
  await spento.contesto.close();

  // spento mentre è collegato: il collegamento cade
  const acceso = await apriStudio({ polpiBle: [{ nome: "Polpo-1A2B", addr: POLPO, rssi: -70, abbinato: true }] });
  await cerca(acceso.pagina);
  await acceso.pagina.click(`${voce(POLPO)} button:text-is('Collega')`);
  await aspettaStato(acceso.pagina, "collegato");
  await finto(acceso.pagina, () => window.__nativoFinto.impostaStato({ bluetooth: "spento" }));
  await aspettaStato(acceso.pagina, "chiuso");
  await avviso(acceso.pagina, "/Il Polpo via Bluetooth si è scollegato/");
  assert.deepEqual(acceso.problemi, []);
  await acceso.contesto.close();
});

test("Polpo via Bluetooth: abbinamento non riuscito o annullato, collegamento rifiutato sul Polpo", { skip: salta }, async () => {
  // codice sbagliato o finestra di Android chiusa
  const sbagliato = await apriStudio({ abbinamento: "annullato" });
  await cerca(sbagliato.pagina);
  await sbagliato.pagina.click(`${voce(POLPO)} button:text-is('Collega')`);
  await avviso(sbagliato.pagina, "/^Abbinamento non riuscito: il codice era sbagliato/");
  await aspettaStato(sbagliato.pagina, "chiuso");
  assert.equal(await sbagliato.pagina.textContent("#st-stato"), "Nessun Polpo collegato.");
  assert.equal((await finto(sbagliato.pagina, () => window.__nativoFinto.chiamate.filter((c) => c[0] === "linkBleScrivi"))).length, 0);
  assert.deepEqual(sbagliato.problemi, []);
  await sbagliato.contesto.close();

  // sul Polpo non è aperto «Abbina un dispositivo»: il Polpo scollega
  const chiusa = await apriStudio({ abbinamento: "finestra chiusa" });
  await cerca(chiusa.pagina);
  await chiusa.pagina.click(`${voce(POLPO)} button:text-is('Collega')`);
  await avviso(chiusa.pagina, "/Impostazioni › Polpo via Bluetooth › Abbina un dispositivo e riprova entro 60 secondi/");
  assert.equal(await stato(chiusa.pagina), "chiuso");
  assert.deepEqual(chiusa.problemi, []);
  await chiusa.contesto.close();

  // «Scollega» mentre Android aspetta il codice: l'apertura si annulla
  const annullato = await apriStudio({ ritardoAbbinamentoMs: 2000 });
  await cerca(annullato.pagina);
  await annullato.pagina.click(`${voce(POLPO)} button:text-is('Collega')`);
  await annullato.pagina.waitForFunction(() => window.__nativoFinto.linkBle.finestre.length === 1);
  assert.match(await annullato.pagina.textContent("#st-stato"), /collegamento in corso… La prima volta Android chiede il codice/);
  assert.equal(await annullato.pagina.isVisible("#st-scollega"), true);
  await annullato.pagina.click("#st-scollega");
  await avviso(annullato.pagina, "/^Collegamento annullato\\./");
  assert.equal(await stato(annullato.pagina), "chiuso");
  await annullato.pagina.waitForTimeout(2300);
  assert.equal(await finto(annullato.pagina, () => window.__nativoFinto.linkBle.aperto), null);
  assert.equal(await stato(annullato.pagina), "chiuso");
  assert.deepEqual(annullato.problemi, []);
  await annullato.contesto.close();

  // il Polpo dice «No» sul suo schermo
  const rifiutato = await apriStudio({ confermaBle: "no", polpiBle: [{ nome: "Polpo-1A2B", addr: POLPO, rssi: -70, abbinato: true }] });
  await cerca(rifiutato.pagina);
  await rifiutato.pagina.click(`${voce(POLPO)} button:text-is('Collega')`);
  await avviso(rifiutato.pagina, "/^Rifiutato sullo schermo del Polpo\\./");
  await aspettaStato(rifiutato.pagina, "aperto");
  await rifiutato.pagina.click("#st-scollega");
  await aspettaStato(rifiutato.pagina, "chiuso");
  assert.equal(await finto(rifiutato.pagina, () => window.__nativoFinto.linkBle.aperto), null);
  await soloRigheDiPolpoLink(rifiutato.pagina);
  assert.deepEqual(rifiutato.problemi, []);
  await rifiutato.contesto.close();
});

test("Polpo via Bluetooth: un Polpo scriptato risponde a un comando qualsiasi; la coda dell'app ha un limite", { skip: salta }, async () => {
  const { pagina, contesto, problemi } = await apriStudio({ polpiBle: [{ nome: "", addr: POLPO, rssi: -90, abbinato: true }], codaBle: 4096 });
  await cerca(pagina);
  // senza nome nell'annuncio
  assert.match(await pagina.textContent(voce(POLPO)), /^Polpo · segnale molto debole \(-90 dBm\) · abbinato: sì/);
  await pagina.click(`${voce(POLPO)} button:text-is('Collega')`);
  await aspettaStato(pagina, "collegato");
  assert.match(await pagina.textContent("#st-stato"), /^Collegato via Bluetooth al Polpo vero «Polpo \(Bluetooth\)»/);
  // il Polpo di prova: risponde a gpio.pins (gli altri comandi restano al Polpo finto)
  await pagina.evaluate(() => {
    window.__nativoFinto.polpoBle = (riga) => {
      const r = JSON.parse(riga);
      return r.cmd === "gpio.pins" ? { id: r.id, ok: true, data: { g1: 1, g2: 2 } } : undefined;
    };
  });
  assert.deepEqual(await pagina.evaluate(() => window.__studio.richiesta("gpio.pins")), { g1: 1, g2: 2 });
  // un comando che il Polpo finto non conosce: l'errore del Polpo arriva com'è
  assert.match(await pagina.evaluate(() => window.__studio.richiesta("gpio.i2c_scan").catch((e) => `${e.codice}: ${e.message}`)), /^unknown_cmd/);
  // oltre il limite della coda l'app risponde false: il trasporto lo dice al client come errore di scrittura
  const esito = await pagina.evaluate(() => {
    const t = window.__studio.client.trasporto;
    try { t.scriviRiga(new Uint8Array(5000).fill(0x20)); return "scritta"; } catch (e) { return e.name + ": " + e.message; }
  });
  assert.equal(esito, "ErroreTrasporto: scrittura via Bluetooth non riuscita");
  await pagina.click("#st-scollega");
  await aspettaStato(pagina, "chiuso");
  await soloRigheDiPolpoLink(pagina);
  assert.deepEqual(problemi, []);
  await contesto.close();
});
