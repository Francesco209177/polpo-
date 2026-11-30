// Modulo «Sentinella Wi-Fi»: il Polpo ascolta l'aria e avvisa degli attacchi Wi-Fi intorno a te (disconnessioni
// forzate, reti gemelle meno protette, qualcuno che imita la tua rete, valanghe di reti finte). Accensione su tutti i
// canali o su uno solo, allarmi dal vivo (evento wids.alarm), statistiche (wids.stats), reti viste e mappa dei canali
// (wids.state), «Le mie reti» (/polpo/wifi/mie_reti.json sulla microSD del Polpo), rapporto nella cassaforte o in un
// file. Solo ascolto: il Polpo non trasmette niente e non conosce gli indirizzi dei dispositivi delle persone.
// Come in Polpo Studio per PC (app/tools/wifi_tools.py); la parte pura è protocolli/wids.js.
import { h, sostituisci, tabella } from "../ui.js";
import { cassaforteAperta, utf8 } from "../comune.js";
import { ErroreLink } from "../link/client.js";
import * as W from "../protocolli/wids.js";

const OGNI_MS = 5000; // mentre la Sentinella è accesa si rileggono reti e canali

const due = (n) => String(n).padStart(2, "0");
function adesso() {
  const d = new Date();
  return {
    creato: `${due(d.getDate())}/${due(d.getMonth() + 1)}/${d.getFullYear()} ${due(d.getHours())}:${due(d.getMinutes())}`,
    file: `${d.getFullYear()}${due(d.getMonth() + 1)}${due(d.getDate())}-${due(d.getHours())}${due(d.getMinutes())}`,
  };
}

export function crea(ctx) {
  let attiva = false; // la Sentinella è accesa (per quanto ne sa lo Studio)
  let scelto = 0; // il canale scelto all'accensione: 0 = tutti
  let attuale = 0;
  let allarmi = [];
  let reti = []; // nell'ordine dell'elenco (W.ordinaReti)
  let canali = W.canali([]);
  let mie = [];
  let mieCaricate = false; // se no, all'accensione il Polpo usa il suo file
  let timer = null;
  const sim = (s = ctx.simulato) => (s ? " (SIMULATO)" : "");

  // ---------------- accensione ----------------
  const sceltaCanale = h("select", { "aria-label": "Canale da ascoltare" },
    h("option", { value: "0" }, "Tutti i canali (1–13, uno dopo l'altro)"),
    Array.from({ length: W.CANALI }, (_, i) => h("option", { value: String(i + 1) }, `Solo il canale ${i + 1}`)));
  const statoEl = h("p", { class: "small", role: "status", "aria-live": "polite", dataset: { sentinella: "spenta" } }, "Sentinella spenta.");
  const mostraStato = (testo) => {
    statoEl.textContent = testo;
    statoEl.dataset.sentinella = attiva ? "accesa" : "spenta";
  };

  const aggiornaTimer = () => {
    if (attiva && ctx.collegato()) {
      if (!timer) timer = setInterval(() => { if (attiva && ctx.collegato()) leggiStato(false); }, OGNI_MS);
    } else if (timer) {
      clearInterval(timer);
      timer = null;
    }
  };

  const accendi = async () => {
    let args;
    try {
      args = W.argomentiAvvio(Number(sceltaCanale.value), mieCaricate ? mie : null);
    } catch (e) { ctx.avvisa(e.message, "errore"); return; }
    try {
      // già accesa (dall'app sul Polpo, o da un collegamento di prima)? Si continua con quella: wids.start direbbe «busy»
      const d = await ctx.richiesta("wids.state");
      if (W.stato(d).active) {
        applicaStato(d);
        ctx.avvisa("La Sentinella era già accesa sul Polpo: mostro i suoi allarmi" + sim() + ".", "ok");
        return;
      }
      ctx.avvisa("Accendo la Sentinella…");
      const r = await ctx.richiesta("wids.start", args, 10000);
      attiva = true;
      scelto = Number(r.channel ?? args.channel);
      const cosa = scelto === 0 ? "tutti i canali" : `il canale ${scelto}`;
      let testo = `Sentinella accesa: ascolta ${cosa}.`;
      if (args.mine) testo += ` Le mie reti: ${W.testoMieReti(args.mine)}.`;
      mostraStato("Accesa · aspetto le prime trame…" + sim());
      ctx.avvisa(testo + sim(), "ok", "wifi");
      aggiornaTimer();
    } catch (e) {
      if (e instanceof ErroreLink && e.codice === "unknown_cmd") ctx.avvisa("Questo Polpo non ha la Sentinella Wi-Fi: aggiorna il firmware alla 0.7.0 o più recente.", "errore");
      else ctx.avvisa(ctx.testoErrore(e), "errore");
    }
  };

  const spegni = async () => {
    try {
      await ctx.richiesta("wids.stop");
      applicaStato(await ctx.richiesta("wids.state"));
      // accesa dall'app sul Polpo: Polpo Link non la spegne
      if (attiva) ctx.avvisa("La Sentinella è stata accesa sullo schermo del Polpo: spegnila dal Polpo.", "errore");
      else ctx.avvisa(`Sentinella spenta. ${W.riassuntoAllarmi(allarmi)}`, "ok", "wifi");
    } catch (e) { ctx.avvisa(ctx.testoErrore(e), "errore"); }
  };

  const leggiStato = async (avvisa = true) => {
    try {
      applicaStato(await ctx.richiesta("wids.state"));
      if (avvisa) ctx.avvisa("Aggiornato" + sim() + ".", "ok");
    } catch (e) { if (avvisa) ctx.avvisa(ctx.testoErrore(e), "errore"); }
  };

  function applicaStato(d) {
    const st = W.stato(d, ctx.simulato);
    attiva = st.active;
    attuale = st.channel;
    reti = W.ordinaReti(st.networks);
    canali = st.channels;
    const prima = allarmi;
    allarmi = W.unisciAllarmi(allarmi, st.alarms);
    aggiornaTimer();
    if (attiva) mostraStato("Accesa · " + W.testoStatistiche({ frames: st.frames, networks: st.networks.length, channel: st.channel }, scelto) + sim());
    else mostraStato("Sentinella spenta." + sim());
    disegnaReti();
    disegnaCanali();
    // l'elenco si ridisegna solo se c'è un allarme nuovo (così un «Che cosa fare» aperto resta aperto)
    if (allarmi.length !== prima.length || allarmi.at(-1) !== prima.at(-1)) disegnaAllarmi();
  }

  // ---------------- eventi ----------------
  ctx.suEvento("wids.alarm", (dati) => {
    const a = W.allarme(dati, ctx.simulato);
    const k = JSON.stringify(W.chiaveAllarme(a));
    if (allarmi.some((x) => JSON.stringify(W.chiaveAllarme(x)) === k)) return;
    allarmi = W.unisciAllarmi(allarmi, [a]);
    disegnaAllarmi();
    ctx.registro.aggiungi("wifi", W.testoAllarme(a), "avviso", a.simulated);
    ctx.avvisa(`Sentinella Wi-Fi: ${W.descrizione(a)}${sim(a.simulated)}`, "errore");
  });
  ctx.suEvento("wids.stats", (dati) => {
    const s = W.statistiche(dati);
    attiva = true;
    attuale = s.channel;
    aggiornaTimer();
    mostraStato("Accesa · " + W.testoStatistiche(s, scelto) + sim());
  });

  // ---------------- allarmi ----------------
  const elencoAllarmi = h("ul", { class: "st-righe", "aria-label": "Allarmi della Sentinella" });
  const riassunto = h("p", { class: "small" });
  function disegnaAllarmi() {
    riassunto.textContent = W.riassuntoAllarmi(allarmi);
    sostituisci(elencoAllarmi, [...allarmi].reverse().map((a) => {
      const [quando, tipo, cosa, bssid, ch, segnale, quanti] = W.rigaAllarme(a);
      return h("li", { dataset: { tipo: a.type } },
        h("strong", {}, cosa), " ", a.simulated ? h("span", { class: "badge sim" }, "Simulato") : null, h("br"),
        h("span", { class: "small" }, `${tipo} · ${quando} dall'accensione · canale ${ch} · ${segnale} · ${quanti} · BSSID ${bssid}`),
        h("details", {}, h("summary", { class: "small" }, "Che cosa fare"), h("p", { class: "small" }, W.consiglio(a.type))));
    }));
    disegnaRapporto();
  }

  // ---------------- reti viste ----------------
  const elencoReti = h("ul", { class: "st-righe", "aria-label": "Reti viste dalla Sentinella" });
  function disegnaReti() {
    const righe = W.righeReti(reti);
    sostituisci(elencoReti, reti.length ? reti.map((r, i) => {
      const [nome, bssid, ch, prot, segnale, tua] = righe[i];
      return h("li", { dataset: { bssid: r.bssid } },
        h("strong", {}, nome), tua ? h("span", { class: "small" }, " · la tua") : null, h("br"),
        h("span", { class: "small" }, `${prot} · canale ${ch} · ${segnale} · BSSID ${bssid}`), " ",
        r.ssid && r.bssid && !r.mine ? h("button", { type: "button", class: "btn btn-ghost", onclick: () => aggiungiMia(r.ssid, r.bssid) }, "È mia") : null);
    }) : [h("li", { class: "small" }, "Nessuna rete vista per ora: accendi la Sentinella e premi «Aggiorna».")]);
  }

  // ---------------- canali ----------------
  const tabellaCanali = h("div", { style: "min-width:0" }); // la tabella scorre da sola, senza allargare la scheda
  const consigliato = h("p", { class: "small" });
  function disegnaCanali() {
    sostituisci(tabellaCanali, tabella([...W.COLONNE_CANALI], W.righeCanali(canali, attuale)));
    consigliato.textContent = W.testoCanaleConsigliato(W.canaleConsigliato(canali));
  }

  // ---------------- le mie reti ----------------
  const elencoMie = h("ul", { class: "st-righe", "aria-label": "Le mie reti" });
  const avvisiMie = h("p", { class: "small" });
  const nuovoSsid = h("input", { type: "text", "aria-label": "Nome della rete (SSID)", placeholder: "Nome della rete" });
  const nuovoBssid = h("input", { type: "text", "aria-label": "BSSID del router", placeholder: "AA:BB:CC:DD:EE:FF", autocapitalize: "characters", spellcheck: "false" });
  function disegnaMie(avvisi = []) {
    sostituisci(elencoMie, mie.length ? mie.map((r) => h("li", { dataset: { ssid: r.ssid } },
      h("strong", {}, W.nomeRete(r.ssid)), " ",
      h("button", { type: "button", class: "btn btn-ghost", onclick: () => { mie = W.togliRete(mie, r.ssid); mieCaricate = true; disegnaMie(); } }, "Togli la rete"), h("br"),
      r.bssids.map((b) => h("span", { class: "small" }, `${b} `,
        h("button", { type: "button", class: "btn btn-ghost", "aria-label": `Togli ${b}`, onclick: () => { mie = W.togliBssid(mie, r.ssid, b); mieCaricate = true; disegnaMie(); } }, "×"), " "))))
      : [h("li", { class: "small" }, mieCaricate ? "Nessuna rete tua." : "Premi «Leggi dal Polpo», oppure aggiungi le tue reti qui sotto.")]);
    avvisiMie.textContent = avvisi.join("\n");
    disegnaRapporto();
  }
  function aggiungiMia(ssid, bssid) {
    try {
      mie = W.aggiungiRete(mie, ssid, bssid);
    } catch (e) { ctx.avvisa(e.message, "errore"); return false; }
    mieCaricate = true;
    disegnaMie([`Aggiunta ${W.nomeRete(ssid)}: ricordati di salvarla sul Polpo.`]);
    ctx.avvisa(`Aggiunta ${W.nomeRete(ssid)} alle mie reti: ricordati di salvarla sul Polpo.`, "ok");
    return true;
  }
  const aggiungiAMano = () => {
    if (aggiungiMia(nuovoSsid.value, nuovoBssid.value)) nuovoBssid.value = "";
  };
  const leggiMie = async () => {
    try {
      const dati = await ctx.client.leggiFile(W.PERCORSO_MIE_RETI);
      const r = W.leggiMieReti(dati);
      mie = r.reti;
      mieCaricate = true;
      disegnaMie(r.avvisi);
      ctx.avvisa(`Le mie reti: ${W.testoMieReti(mie)}${sim()}.`, "ok");
    } catch (e) {
      if (e instanceof ErroreLink && e.codice === "io_error") {
        mie = [];
        mieCaricate = true;
        disegnaMie();
        ctx.avvisa("Sul Polpo non c'è ancora il file delle tue reti: aggiungile qui e salvale.");
      } else if (e instanceof W.MieRetiNonValide) ctx.avvisa(e.message, "errore");
      else ctx.avvisa(ctx.testoErrore(e), "errore");
    }
  };
  const salvaMie = async () => {
    const r = W.normalizzaMieReti(mie);
    mie = r.reti;
    mieCaricate = true;
    disegnaMie(r.avvisi);
    try {
      await ctx.client.scriviFile(W.PERCORSO_MIE_RETI, utf8(W.scriviMieReti(mie)));
      let t = `Le mie reti salvate sul Polpo: ${W.testoMieReti(mie)}.`;
      if (attiva) t += " Valgono dalla prossima accensione della Sentinella.";
      ctx.avvisa(t + sim(), "ok", "wifi");
    } catch (e) {
      if (e instanceof ErroreLink && e.codice === "io_error") {
        ctx.avvisa(`Non riesco a scrivere ${W.PERCORSO_MIE_RETI}: manca la cartella /polpo/wifi? La crea il firmware 0.7.0 o più recente.`, "errore");
      } else ctx.avvisa(ctx.testoErrore(e), "errore");
    }
  };

  // ---------------- rapporto ----------------
  const anteprima = h("pre", { class: "st-log", "aria-label": "Anteprima del rapporto" });
  const testoRapporto = (creato) => W.testoRapporto(allarmi, { creato, firmware: ctx.collegato() ? String(ctx.info.firmware || "") : "", mieReti: mieCaricate ? mie : null });
  function disegnaRapporto() {
    anteprima.textContent = testoRapporto(adesso().creato);
  }
  const origineRapporto = () => (allarmi.some((a) => a.simulated) || (ctx.collegato() && ctx.simulato) ? "simulato" : "reale");
  const salvaInCassaforte = async () => {
    const c = cassaforteAperta(ctx);
    if (!c) return;
    const t = adesso();
    const nome = W.nomeFileRapporto(t.file);
    try {
      await c.aggiungi("diagnostica", nome, utf8(testoRapporto(t.creato)), { origine: origineRapporto(), meta: { tipo: "sentinella-wifi", allarmi: allarmi.length } });
      ctx.avvisa(`Rapporto salvato nella cassaforte: ${nome}`, "ok");
      ctx.registro.aggiungi("wifi", `Rapporto della Sentinella salvato (${nome})`, "ok", origineRapporto() === "simulato");
    } catch (e) { ctx.avvisa(ctx.testoErrore(e), "errore"); }
  };
  const salvaTesto = () => {
    const t = adesso();
    ctx.salvaFile(new Blob([testoRapporto(t.creato)], { type: "text/plain;charset=utf-8" }), W.nomeFileRapporto(t.file, "txt"));
  };
  const salvaCsv = () => {
    ctx.salvaFile(new Blob([W.csvAllarmi(allarmi)], { type: "text/csv;charset=utf-8" }), W.nomeFileRapporto(adesso().file, "csv"));
  };

  // ---------------- aria simulata (solo con il Polpo virtuale) ----------------
  // Il firmware del Polpo virtuale sente solo le trame che il «mondo» mette nell'aria (comando «aria» del simulatore):
  // le reti di sempre, oppure un attacco da riconoscere. Nessuna onda radio: è tutto SIMULATO.
  const RETE_ESEMPIO = { ssid: "Casa-Bianchi", bssid: "A4:91:B1:2C:10:5E", channel: 6 }; // una rete del mondo simulato
  const bersaglio = () => reti.find((r) => r.ssid && r.bssid && r.channel && !r.bssid.startsWith("DE:AD:BE:EF")) || RETE_ESEMPIO;
  const aria = (comando, cosa) => {
    if (!ctx.virtuale || !ctx.simulato || !ctx.collegato()) { ctx.avvisa("Gli attacchi di prova si fanno solo con il Polpo virtuale collegato.", "errore"); return; }
    const r = ctx.virtuale.mondo({ cmd: "aria", ...comando });
    if (r && r.ok === false) {
      ctx.avvisa(r.errore === "comando sconosciuto" ? "Il Polpo virtuale non ha ancora l'aria della Sentinella: serve il firmware 0.7.0." : `Non succede nulla: ${r.errore}.`, "errore");
      return;
    }
    ctx.avvisa(`Aria simulata: ${cosa}.${attiva ? "" : " Accendi la Sentinella per sentirlo."} (SIMULATO)`);
  };
  const prove = [
    ["Le reti di sempre", () => aria({ tipo: "beacon", quante: 40, ogni_ms: 100 }, "le reti del mondo simulato trasmettono i loro beacon")],
    ["Disconnessioni forzate", () => {
      const b = bersaglio();
      aria({ tipo: "deauth", bssid: b.bssid, canale: b.channel, quante: 400, ogni_ms: 20, rssi: -40 }, `qualcuno manda disconnessioni forzate a ${W.nomeRete(b.ssid, b.bssid)}`);
    }],
    ["Rete gemella aperta", () => {
      const b = bersaglio();
      aria({ tipo: "beacon", ssid: b.ssid, bssid: "DE:AD:BE:EF:00:01", canale: b.channel, sicurezza: "aperta", rssi: -45, quante: 80, ogni_ms: 100 }, `compare una copia aperta di ${W.nomeRete(b.ssid, b.bssid)}`);
    }],
    ["Imita una mia rete", () => {
      if (!mie.length) { ctx.avvisa("Per imitare una tua rete serve conoscerne una: aggiungila in «Le mie reti», salvala e riaccendi la Sentinella.", "errore"); return; }
      const m = mie[0];
      const vista = reti.find((r) => r.ssid === m.ssid && r.channel);
      aria({ tipo: "beacon", ssid: m.ssid, bssid: "DE:AD:BE:EF:00:02", canale: vista ? vista.channel : 6, sicurezza: vista && vista.auth !== "unknown" ? vista.auth.replace("open", "aperta") : "wpa2", rssi: -50, quante: 80, ogni_ms: 100 },
        `un router sconosciuto trasmette il nome di ${W.nomeRete(m.ssid)}`);
    }],
    ["Reti finte a valanga", () => aria({ tipo: "flood", canale: scelto || 6, quante: 1000, ogni_ms: 10, rssi: -60 }, "compaiono centinaia di reti finte")],
  ];
  const provaVirtuale = h("details", { class: "st-mondo", hidden: true },
    h("summary", {}, "Prova la Sentinella (aria simulata)"),
    h("p", { class: "small" }, "Solo con il Polpo virtuale: fai succedere un attacco attorno a lui e guarda l'allarme che arriva. Tutto SIMULATO."),
    h("div", { class: "btn-row" }, prove.map(([t, fn]) => h("button", { type: "button", class: "btn btn-ghost", onclick: fn }, t))));

  const bottone = (testo, fn, classe = "btn btn-ghost") => h("button", { type: "button", class: classe, onclick: fn }, testo);
  const el = h("div", {},
    h("p", { class: "small" }, "Solo ascolto: il Polpo non trasmette niente. Dalle trame legge solo i BSSID dei router e i nomi delle reti, mai gli indirizzi dei dispositivi delle persone."),
    h("div", { class: "st-griglia" },
      ctx.scheda("wifi.sentinel",
        h("label", {}, "Ascolta ", sceltaCanale),
        h("div", { class: "btn-row" }, bottone("Accendi la Sentinella", accendi, "btn btn-studio"), bottone("Spegni", spegni), bottone("Aggiorna", () => leggiStato(true))),
        statoEl, provaVirtuale, riassunto, elencoAllarmi,
        h("div", { class: "btn-row" }, bottone("Svuota l'elenco", () => { allarmi = []; disegnaAllarmi(); }))),
      ctx.scheda("wifi.channels",
        h("p", { class: "small" }, "Trame di gestione sentite su ogni canale; ◀ è quello che il Polpo sta ascoltando."),
        tabellaCanali, consigliato,
        h("h4", {}, "Reti viste"), h("p", { class: "small" }, "Non vengono salvate (privacy)."), elencoReti),
      ctx.scheda("wifi.mine",
        h("p", { class: "small" }, `Le tue reti e i loro router (BSSID): se un altro router trasmette lo stesso nome scatta «Qualcuno imita la tua rete». Al massimo ${W.MAX_RETI} reti e ${W.MAX_BSSID} BSSID per rete; stanno sul Polpo, in ${W.PERCORSO_MIE_RETI}.`),
        h("div", { class: "btn-row" }, bottone("Leggi dal Polpo", leggiMie), bottone("Salva sul Polpo", salvaMie)),
        elencoMie, avvisiMie,
        h("div", { class: "st-campi" }, nuovoSsid, nuovoBssid),
        h("div", { class: "btn-row" }, bottone("Aggiungi", aggiungiAMano))),
      ctx.scheda("wifi.report",
        h("div", { class: "btn-row" }, bottone("Salva nella cassaforte", salvaInCassaforte), bottone("Salva come testo", salvaTesto), bottone("Salva come CSV", salvaCsv)),
        h("details", {}, h("summary", {}, "Anteprima"), anteprima))),
  );
  disegnaAllarmi();
  disegnaReti();
  disegnaCanali();
  disegnaMie();
  ctx.suAggiornamento(() => {
    provaVirtuale.hidden = !(ctx.virtuale && ctx.simulato && ctx.collegato());
    if (!ctx.collegato() && attiva) {
      attiva = false;
      mostraStato("Sentinella spenta: il Polpo non è collegato.");
    }
    aggiornaTimer();
  });
  return { id: "wifi", titolo: "Sentinella Wi-Fi", el };
}
