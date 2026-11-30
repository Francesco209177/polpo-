// Modulo «Rete» (firmware 0.8.0): il Polpo si collega alle tue reti Wi-Fi come un telefono e offre alcuni strumenti
// di rete. Reti salvate (net.saved; aggiungi con net.save, che chiede conferma sullo schermo del Polpo; dimentica con
// net.forget), collegamento (net.connect / net.disconnect), informazioni (net.info), dispositivi della tua rete
// (net.discover) e porte comuni di uno di essi (net.ports), ping con grafico (net.ping), DNS (net.dns) e il rapporto.
// Le regole le fa rispettare il Polpo: dispositivi e porte solo sulla rete salvata come tua, privata, nel /24 del Polpo;
// quando rifiuta («denied») qui si spiega perché. La password va al Polpo una volta sola: il campo si svuota appena la
// richiesta parte e Studio non la tiene da nessuna parte (memoria del browser, registro, rapporti).
// Come in Polpo Studio per PC (app/tools/rete_tools.py); la parte pura è protocolli/rete.js.
import { h, sostituisci, tabella } from "../ui.js";
import { cassaforteAperta, utf8 } from "../comune.js";
import { ErroreLink } from "../link/client.js";
import * as R from "../protocolli/rete.js";

const T_SALVA = 35000; // conferma sullo schermo del Polpo (20 s) e scrittura
const T_COLLEGA = 30000;
const T_SCOPERTA = 60000; // 254 indirizzi, poi mDNS e SSDP
const T_PORTE = 20000; // 20 porte × 300 ms
const T_DNS = 10000;

const due = (n) => String(n).padStart(2, "0");
function adesso() {
  const d = new Date();
  return {
    creato: `${due(d.getDate())}/${due(d.getMonth() + 1)}/${d.getFullYear()} ${due(d.getHours())}:${due(d.getMinutes())}`,
    file: `${d.getFullYear()}${due(d.getMonth() + 1)}${due(d.getDate())}-${due(d.getHours())}${due(d.getMinutes())}`,
  };
}

/** Il ping come linea su una tela: un punto per risposta (asse da 0 alla più lenta), una × rossa per le perse. */
function disegnaPing(tela, punti) {
  const g = tela.getContext("2d");
  const dpr = devicePixelRatio || 1;
  const w = (tela.width = tela.clientWidth * dpr || 600), hh = (tela.height = 120 * dpr);
  g.clearRect(0, 0, w, hh);
  if (!punti.length) return;
  const colore = getComputedStyle(tela).color;
  const sx = 12 * dpr, dx = 12 * dpr, su = 12 * dpr, giu = 12 * dpr;
  const larga = w - sx - dx, alta = hh - su - giu;
  const x = (i) => sx + (punti.length > 1 ? (i * larga) / (punti.length - 1) : larga / 2);
  const y = (f) => su + alta - f * alta;
  g.lineWidth = 2 * dpr;
  g.strokeStyle = colore;
  g.beginPath();
  let aperta = false;
  punti.forEach((p, i) => {
    if (p.frazione === null) { aperta = false; return; } // una persa interrompe la linea
    if (aperta) g.lineTo(x(i), y(p.frazione)); else { g.moveTo(x(i), y(p.frazione)); aperta = true; }
  });
  g.stroke();
  punti.forEach((p, i) => {
    if (p.frazione === null) {
      g.strokeStyle = "#d9534f";
      const c = x(i), r = 5 * dpr, b = y(0);
      g.beginPath();
      g.moveTo(c - r, b - r); g.lineTo(c + r, b + r); g.moveTo(c - r, b + r); g.lineTo(c + r, b - r);
      g.stroke();
    } else {
      g.fillStyle = colore;
      g.beginPath();
      g.arc(x(i), y(p.frazione), 3.5 * dpr, 0, 2 * Math.PI);
      g.fill();
    }
  });
}

export function crea(ctx) {
  let salvate = [];
  let info = null; // l'ultima risposta di net.info (o net.connect)
  let dispositivi = [];
  const porteAperte = {}; // indirizzo → porte aperte, per il rapporto
  let ultimoPing = null;
  let datiSimulati = false; // qualcosa di ciò che si vede viene dal Polpo virtuale
  const sim = (s = ctx.simulato) => (s ? " (SIMULATO)" : "");
  const nota = (s) => { datiSimulati = datiSimulati || !!s; };
  /** Un errore del Polpo, spiegato in parole (protocolli/rete.js, spiegaErrore). */
  const errore = (cmd, e) => ctx.avvisa(e instanceof ErroreLink ? R.spiegaErrore(cmd, e.codice, e.message) : ctx.testoErrore(e), "errore");
  const bottone = (testo, fn, classe = "btn btn-ghost") => h("button", { type: "button", class: classe, onclick: fn }, testo);

  // ---------------- reti salvate ----------------
  const elencoSalvate = h("ul", { class: "st-righe", "aria-label": "Reti salvate sul Polpo" });
  function disegnaSalvate() {
    const collegata = info && info.connected ? info.ssid : "";
    const righe = R.righeRetiSalvate(salvate, collegata);
    sostituisci(elencoSalvate, salvate.length ? salvate.map((r, i) => {
      const [nome, tua, stato] = righe[i];
      return h("li", { dataset: { ssid: r.ssid } },
        h("strong", {}, nome), tua ? h("span", { class: "small" }, " · tua") : null, stato ? h("span", { class: "small" }, ` · ${stato}`) : null, h("br"),
        bottone("Collega", () => collega(r.ssid)), " ", bottone("Dimentica", () => dimentica(r.ssid)));
    }) : [h("li", { class: "small" }, "Nessuna rete salvata (o non ancora lette): premi «Aggiorna».")]);
  }
  const leggiSalvate = async (avvisa = true) => {
    try {
      const d = await ctx.richiesta("net.saved");
      salvate = R.retiSalvate(d);
      nota(d.simulated);
      disegnaSalvate();
      if (avvisa) ctx.avvisa(`Reti salvate sul Polpo: ${salvate.map((r) => R.nomeRete(r.ssid)).join(", ") || "nessuna"}${sim()}.`, "ok");
    } catch (e) { errore("net.saved", e); }
  };

  const ssidIn = h("input", { type: "text", "aria-label": "Nome della rete (SSID)", placeholder: "Nome della rete", autocomplete: "off", spellcheck: "false" });
  const pwIn = h("input", { type: "password", "aria-label": "Password della rete", placeholder: "Password (vuota per una rete aperta)", autocomplete: "off", spellcheck: "false", autocapitalize: "off" });
  const mostraPw = h("input", { type: "checkbox", "aria-label": "Mostra la password" });
  mostraPw.addEventListener("change", () => { pwIn.type = mostraPw.checked ? "text" : "password"; });
  const mia = h("input", { type: "checkbox", "aria-label": "È una rete mia" });
  const salva = async () => {
    let args;
    try {
      args = R.argomentiSalva(ssidIn.value, pwIn.value, mia.checked);
    } catch (e) { ctx.avvisa(e.message, "errore"); return; }
    // la password parte una volta sola: il campo si svuota subito, prima ancora della risposta
    pwIn.value = "";
    mostraPw.checked = false;
    pwIn.type = "password";
    const { ssid, mine } = args;
    ctx.avvisa(`Conferma sullo schermo del Polpo per salvare la rete ${R.nomeRete(ssid)}…`);
    try {
      const richiesta = ctx.richiesta("net.save", args, T_SALVA);
      args = null;
      await richiesta;
      ctx.avvisa(`Rete ${R.nomeRete(ssid)} salvata sul Polpo${mine ? " come tua" : ""}${sim()}.`, "ok", "rete");
      ssidIn.value = "";
      mia.checked = false;
      await leggiSalvate(false);
    } catch (e) { args = null; errore("net.save", e); }
  };
  const collega = async (ssid) => {
    try {
      // Sentinella e collegamento non vanno insieme: il Polpo risponderebbe «busy» (e il client riproverebbe fino
      // alla scadenza), quindi lo si dice subito
      let accesa = false;
      try { accesa = (await ctx.richiesta("wids.state")).active === true; } catch { /* firmware senza Sentinella */ }
      if (accesa) { ctx.avvisa(R.spiegaErrore("net.connect", "busy", "la Sentinella Wi-Fi è accesa"), "errore"); return; }
      ctx.avvisa(`Il Polpo si collega a ${R.nomeRete(ssid)}…`);
      applicaInfo(await ctx.richiesta("net.connect", { ssid }, T_COLLEGA));
      ctx.avvisa(`Collegato a ${R.nomeRete(ssid)}: indirizzo ${info.ip || "—"}${sim()}.`, "ok", "rete");
    } catch (e) { errore("net.connect", e); }
  };
  const scollega = async () => {
    try {
      await ctx.richiesta("net.disconnect");
      ctx.avvisa(`Il Polpo si è scollegato dalla rete${sim()}.`, "ok", "rete");
      await leggiInfo(false);
    } catch (e) { errore("net.disconnect", e); }
  };
  const dimentica = async (ssid) => {
    if (!confirm(`Il Polpo dimentica ${R.nomeRete(ssid)} e la sua password. Continuare?`)) return;
    try {
      await ctx.richiesta("net.forget", { ssid });
      ctx.avvisa(`Rete ${R.nomeRete(ssid)} dimenticata dal Polpo${sim()}.`, "ok", "rete");
      await leggiSalvate(false);
      await leggiInfo(false);
    } catch (e) { errore("net.forget", e); }
  };

  // ---------------- informazioni ----------------
  const statoRete = h("p", { class: "small", role: "status", "aria-live": "polite", dataset: { rete: "sconosciuta" } }, "Collegamento alla rete: premi «Aggiorna».");
  const tabellaInfo = h("div", { style: "min-width:0" });
  const suggerimento = h("p", { class: "small" });
  function applicaInfo(d) {
    info = R.info(d, ctx.simulato);
    nota(info.simulated);
    sostituisci(tabellaInfo, tabella([...R.COLONNE_INFO], R.righeInfo(info)));
    statoRete.dataset.rete = info.connected ? "collegato" : "scollegato";
    statoRete.textContent = info.connected
      ? `Collegato a ${R.nomeRete(info.ssid)} (${info.mine ? "tua" : "non tua"}) · Polpo ${info.ip || "—"} · segnale ${R.segnale(info.rssi)}${sim()}`
      : `Il Polpo non è collegato a nessuna rete${sim()}.`;
    const perche = R.scopertaPossibile(info);
    suggerimento.textContent = perche === null ? `Dispositivi e porte: si può cercare in ${R.intervalloScoperta(info)}.` : `Dispositivi e porte: no, perché ${perche}.`;
    disegnaSalvate();
    disegnaRapporto();
  }
  const leggiInfo = async (avvisa = true) => {
    try {
      applicaInfo(await ctx.richiesta("net.info"));
      if (avvisa) ctx.avvisa(`Informazioni aggiornate${sim()}.`, "ok");
    } catch (e) { errore("net.info", e); }
  };

  // ---------------- dispositivi ----------------
  const elencoDispositivi = h("ul", { class: "st-righe", "aria-label": "Dispositivi della mia rete" });
  function disegnaDispositivi() {
    const righe = R.righeDispositivi(dispositivi, info);
    sostituisci(elencoDispositivi, dispositivi.length ? dispositivi.map((v, i) => {
      const [ip, nome, servizi, mac] = righe[i];
      return h("li", { dataset: { ip } },
        h("strong", {}, nome), h("br"), h("span", { class: "small" }, `${ip} · ${servizi} · MAC ${mac}`), " ",
        bottone("Porte", () => { ipPorte.value = ip; controllaPorte(); }));
    }) : [h("li", { class: "small" }, "Nessun dispositivo per ora.")]);
  }
  const scopri = async () => {
    ctx.avvisa("Il Polpo cerca i dispositivi della tua rete (può volerci qualche secondo)…");
    try {
      const d = await ctx.richiesta("net.discover", null, T_SCOPERTA);
      dispositivi = R.dispositivi(d);
      nota(d.simulated);
      disegnaDispositivi();
      disegnaRapporto();
      ctx.avvisa(`Dispositivi trovati sulla tua rete: ${dispositivi.length}${sim()}.`, "ok", "rete");
    } catch (e) { errore("net.discover", e); }
  };

  // ---------------- porte ----------------
  const ipPorte = h("input", { type: "text", inputmode: "decimal", "aria-label": "Indirizzo IP del dispositivo", placeholder: "192.168.1.20", autocomplete: "off" });
  const tabellaPorte = h("div", { style: "min-width:0" });
  const riassuntoPorte = h("p", { class: "small" });
  const controllaPorte = async () => {
    let args;
    try { args = R.argomentiPorte(ipPorte.value); } catch (e) { ctx.avvisa(e.message, "errore"); return; }
    sostituisci(tabellaPorte);
    riassuntoPorte.textContent = "";
    ctx.avvisa(`Il Polpo controlla le porte comuni di ${args.ip}…`);
    try {
      const d = await ctx.richiesta("net.ports", args, T_PORTE);
      const aperte = R.porte(d);
      porteAperte[args.ip] = aperte;
      nota(d.simulated);
      if (aperte.length) sostituisci(tabellaPorte, tabella([...R.COLONNE_PORTE], R.righePorte(aperte)));
      const t = R.testoPorte(args.ip, aperte) + sim();
      riassuntoPorte.textContent = t;
      ctx.avvisa(t, "ok", "rete");
      disegnaRapporto();
    } catch (e) { errore("net.ports", e); }
  };

  // ---------------- ping e DNS ----------------
  const hostIn = h("input", { type: "text", "aria-label": "Indirizzo o nome da raggiungere", placeholder: "192.168.1.1 o esempio.it", autocomplete: "off", autocapitalize: "off", spellcheck: "false" });
  const quante = h("select", { "aria-label": "Quante volte" },
    Array.from({ length: R.MAX_PING }, (_, i) => h("option", { value: String(i + 1), selected: i + 1 === R.PING_PREDEFINITO }, String(i + 1))));
  const tela = h("canvas", { class: "st-grafico", role: "img", "aria-label": "Grafico del ping" });
  const riassuntoPing = h("p", { class: "small", "aria-label": "Risultato del ping" });
  const rigaPing = h("p", { class: "st-mono", "aria-label": "Il ping in una riga", style: "font-size:1.3em;font-family:monospace" });
  const ping = async () => {
    let args;
    try { args = R.argomentiPing(hostIn.value, Number(quante.value)); } catch (e) { ctx.avvisa(e.message, "errore"); return; }
    ctx.avvisa(`Ping verso ${args.host}…`);
    try {
      const d = await ctx.richiesta("net.ping", args, 5000 + 2000 * args.count);
      const p = R.ping(d, args.host, ctx.simulato);
      ultimoPing = p;
      nota(p.simulated);
      const punti = R.puntiPing(p.replies);
      disegnaPing(tela, punti);
      tela.setAttribute("aria-label", "Tempi di risposta: " + punti.map((x) => `${x.seq}: ${x.ms === null ? "persa" : x.ms + " ms"}`).join(", "));
      const t = R.testoPing(p) + sim();
      riassuntoPing.textContent = t;
      rigaPing.textContent = R.graficoPing(p.replies);
      ctx.avvisa(t, "ok", "rete");
      disegnaRapporto();
    } catch (e) { errore("net.ping", e); }
  };
  const nomeIn = h("input", { type: "text", "aria-label": "Nome da cercare", placeholder: "esempio.it", autocomplete: "off", autocapitalize: "off", spellcheck: "false" });
  const risultatoDns = h("p", { class: "small", "aria-label": "Risultato del DNS" });
  const dns = async () => {
    let args;
    try { args = R.argomentiDns(nomeIn.value); } catch (e) { ctx.avvisa(e.message, "errore"); return; }
    risultatoDns.textContent = "";
    try {
      const d = await ctx.richiesta("net.dns", args, T_DNS);
      const t = R.testoDns(args.name, R.indirizziDns(d)) + sim();
      risultatoDns.textContent = t;
      ctx.avvisa(t, "ok");
    } catch (e) { errore("net.dns", e); }
  };

  // ---------------- rapporto ----------------
  const anteprima = h("pre", { class: "st-log", "aria-label": "Anteprima del rapporto" });
  const testoRapporto = (creato) => R.testoRapporto(info, dispositivi, {
    creato, firmware: ctx.collegato() ? String(ctx.info.firmware || "") : "", porteAperte, ping: ultimoPing, simulato: datiSimulati,
  });
  function disegnaRapporto() { anteprima.textContent = testoRapporto(adesso().creato); }
  const origine = () => (datiSimulati || (ctx.collegato() && ctx.simulato) ? "simulato" : "reale");
  const salvaInCassaforte = async () => {
    const c = cassaforteAperta(ctx);
    if (!c) return;
    const t = adesso();
    const nome = R.nomeFileRapporto(t.file);
    try {
      await c.aggiungi("diagnostica", nome, utf8(testoRapporto(t.creato)), { origine: origine(), meta: { tipo: "rete", dispositivi: dispositivi.length } });
      ctx.avvisa(`Rapporto salvato nella cassaforte: ${nome}`, "ok");
      ctx.registro.aggiungi("rete", `Rapporto della rete salvato (${nome})`, "ok", origine() === "simulato");
    } catch (e) { ctx.avvisa(ctx.testoErrore(e), "errore"); }
  };
  const salvaTesto = () => {
    const t = adesso();
    ctx.salvaFile(new Blob([testoRapporto(t.creato)], { type: "text/plain;charset=utf-8" }), R.nomeFileRapporto(t.file));
  };

  const el = h("div", {},
    h("p", { class: "small" }, "Il Polpo si collega alle tue reti Wi-Fi come un telefono. Dispositivi e porte si cercano solo sulla rete salvata come tua, privata, nel /24 in cui sta il Polpo: lo decide il Polpo. Ping e DNS funzionano ovunque."),
    statoRete,
    h("div", { class: "st-griglia" },
      ctx.scheda("net.connect",
        h("div", { class: "btn-row" }, bottone("Aggiorna", () => leggiSalvate(true)), bottone("Scollega", scollega)),
        elencoSalvate,
        h("h4", {}, "Aggiungi una rete"),
        h("div", { class: "st-campi" }, ssidIn, pwIn),
        h("label", { class: "small" }, mostraPw, " Mostra la password"), " ",
        h("label", { class: "small" }, mia, " È una rete mia (così si possono cercare dispositivi e porte)"),
        h("div", { class: "btn-row" }, bottone("Salva sul Polpo", salva, "btn btn-studio")),
        h("p", { class: "small" }, R.NOTA_PASSWORD + " Il Polpo chiede conferma sul suo schermo.")),
      ctx.scheda("net.info",
        h("div", { class: "btn-row" }, bottone("Aggiorna", () => leggiInfo(true))),
        tabellaInfo, suggerimento),
      ctx.scheda("net.discover",
        h("p", { class: "small" }, "Il Polpo chiede chi c'è agli indirizzi del suo /24 (ARP) e ascolta i nomi annunciati (mDNS, SSDP). Niente pagine scaricate, niente indirizzi pubblici."),
        h("div", { class: "btn-row" }, bottone("Cerca i dispositivi della mia rete", scopri, "btn btn-studio")),
        elencoDispositivi,
        h("h4", {}, "Rapporto"),
        h("div", { class: "btn-row" }, bottone("Salva nella cassaforte", salvaInCassaforte), bottone("Salva come testo", salvaTesto)),
        h("details", {}, h("summary", {}, "Anteprima"), anteprima),
        h("p", { class: "small" }, "Il rapporto non contiene password.")),
      ctx.scheda("net.ports",
        h("p", { class: "small" }, "Il Polpo prova a collegarsi alle 20 porte comuni (una alla volta, 300 ms ciascuna) e guarda solo se rispondono: nessun dato inviato, nessuna prova di password."),
        h("div", { class: "st-campi" }, ipPorte),
        h("div", { class: "btn-row" }, bottone("Controlla le porte", controllaPorte)),
        tabellaPorte, riassuntoPorte),
      ctx.scheda("net.ping",
        h("div", { class: "st-campi" }, hostIn, h("label", { class: "small" }, "Quante volte ", quante)),
        h("div", { class: "btn-row" }, bottone("Ping", ping)),
        tela, riassuntoPing, rigaPing),
      ctx.scheda("net.dns",
        h("div", { class: "st-campi" }, nomeIn),
        h("div", { class: "btn-row" }, bottone("Cerca", dns)),
        risultatoDns),
      ctx.scheda("net.signal",
        h("p", { class: "small" }, "Sul Polpo, in Wi-Fi › Cercatore di segnale: scegli il router e il Polpo suona più in fretta man mano che ti avvicini. Si usa con il Polpo in mano: da qui non c'è niente da comandare."))),
  );
  disegnaSalvate();
  disegnaDispositivi();
  disegnaRapporto();
  ctx.suAggiornamento(() => {
    if (!ctx.collegato() && info && info.connected) {
      statoRete.dataset.rete = "sconosciuta";
      statoRete.textContent = "Polpo non collegato a Studio.";
    }
  });
  return { id: "rete", titolo: "Rete", el };
}
