  // Only for --workers. A module is compiled once, each worker owns its memory.
  let compilation;
  async function equipe(nombre, preparer, donnees) {
    if (!Number.isInteger(nombre) || nombre < 1 || nombre > 32)
      throw new RangeError('Clair : choisissez entre 1 et 32 workers');
    if (typeof Worker !== 'function') throw new Error('Clair : Web Workers indisponibles');
    if (typeof preparer !== 'function') throw new TypeError('Clair : fonction de préparation requise');
    if (!compilation) compilation = WebAssembly.compile(Uint8Array.from(atob(wasm), c => c.charCodeAt(0)));
    const module = await compilation;

    // This function runs in the worker, without access to the page's variables.
    function atelier(ouvrir, init) {
      let executer;
      self.onmessage = async ({ data }) => {
        try {
          if (!executer) {
            executer = await init(await ouvrir({ module: data.module }), data.donnees);
            if (typeof executer !== 'function') throw new TypeError('Fonction de calcul manquante');
            self.postMessage({ pret: true });
          } else {
            const transferts = [];
            const valeur = await executer(data, transferts);
            self.postMessage({ valeur }, transferts);
          }
        } catch (e) {
          self.postMessage({ erreur: String(e) });
        }
      };
    }
    const source = '(' + atelier + ')(' + ouvre + ', (' + preparer + '))';
    const url = URL.createObjectURL(new Blob([source], { type: 'text/javascript' }));
    const membres = [], file = [];
    let arret, reste = nombre, pret, echec;
    const lancement = new Promise((ok, non) => { pret = ok; echec = non; });

    function terminer(erreur) {
      if (arret) return;
      arret = erreur;
      echec(erreur);
      for (const q of membres) {
        q.w.terminate();
        if (q.tache) q.tache.non(erreur);
        q.tache = null;
      }
      for (const t of file) t.non(erreur);
      file.length = 0;
    }
    function suivant(q) {
      // Only one outstanding message per worker, so a fast worker can take more.
      while (!arret && !q.tache && file.length) {
        q.tache = file.shift();
        try { q.w.postMessage(q.tache.entree); }
        catch (e) { q.tache.non(e); q.tache = null; }
      }
    }
    function calculer(entree) {
      if (arret) return Promise.reject(arret);
      return new Promise((ok, non) => {
        file.push({ entree, ok, non });
        const libre = membres.find(q => !q.tache);
        if (libre) suivant(libre);
      });
    }
    const delai = setTimeout(() => terminer(new Error('Clair : démarrage trop long')), 30000);
    try {
      for (let i = 0; i < nombre; i++) {
        const w = new Worker(url), q = { w, tache: null };
        membres.push(q);
        w.onerror = e => terminer(new Error(e.message || 'Clair : démarrage du worker impossible'));
        w.onmessageerror = () => terminer(new Error('Clair : résultat illisible'));
        w.onmessage = ({ data }) => {
          if (arret) return;
          if (data.erreur !== undefined) return terminer(new Error(data.erreur));
          if (data.pret) { if (--reste === 0) pret(); return; }
          q.tache.ok(data.valeur);
          q.tache = null;
          suivant(q);
        };
        w.postMessage({ module, donnees });
      }
    } catch (e) { terminer(e); }
    try { await lancement; }
    finally { clearTimeout(delai); URL.revokeObjectURL(url); }
    return { nombre, calculer, fermer: () => terminer(new Error('Clair : équipe fermée')) };
  }
