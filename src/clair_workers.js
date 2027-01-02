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
    const script = new Blob([source], { type: 'text/javascript' });
    const membres = [], file = [], lancements = new Set();
    let arret, limite = nombre;

    function terminer(erreur) {
      if (arret) return;
      arret = erreur;
      for (const annuler of lancements) annuler(erreur);
      for (const q of membres) {
        q.w.terminate();
        if (q.tache) q.tache.non(erreur);
        q.tache = null;
      }
      for (const t of file) t.non(erreur);
      file.length = 0;
    }
    function repartir() {
      // Only one outstanding message per worker. Lowering the limit lets
      // current tasks finish, without starting more than the new budget.
      if (arret || !file.length) return;
      let places = limite;
      for (const q of membres) if (q.tache) places--;
      for (const q of membres) {
        if (places <= 0 || !file.length) break;
        while (!q.tache && file.length) {
          q.tache = file.shift();
          try { q.w.postMessage(q.tache.entree); places--; }
          catch (e) { q.tache.non(e); q.tache = null; }
        }
      }
    }
    function calculer(entree) {
      if (arret) return Promise.reject(arret);
      return new Promise((ok, non) => {
        file.push({ entree, ok, non });
        repartir();
      });
    }
    function limiter(n) {
      if (arret) throw arret;
      if (!Number.isInteger(n) || n < 1 || n > membres.length) throw new RangeError('Clair : limite invalide');
      limite = n;
      repartir();
    }
    function ajouter(init) {
      return new Promise((ok, non) => {
        if (arret) return non(arret);
        if (membres.length + lancements.size >= 32) return non(new RangeError('Clair : équipe complète'));
        const url = URL.createObjectURL(script);
        let w;
        const delai = setTimeout(() => annuler(new Error('Clair : démarrage trop long')), 30000);
        function fini() {
          clearTimeout(delai);
          URL.revokeObjectURL(url);
          lancements.delete(annuler);
        }
        function annuler(e) {
          if (!lancements.has(annuler)) return;
          fini();
          if (w) w.terminate();
          non(e);
        }
        lancements.add(annuler);
        try {
          w = new Worker(url);
          const q = { w, tache: null };
          let pret = false;
          const erreur = e => pret ? terminer(e) : annuler(e);
          w.onerror = e => erreur(new Error(e.message || 'Clair : worker indisponible'));
          w.onmessageerror = () => erreur(new Error('Clair : résultat illisible'));
          w.onmessage = ({ data }) => {
            if (arret || (!pret && !lancements.has(annuler))) return;
            if (data.erreur !== undefined) return erreur(new Error(data.erreur));
            if (data.pret) {
              fini();
              pret = true;
              membres.push(q);
              ok(membres.length);
              return;
            }
            q.tache.ok(data.valeur);
            q.tache = null;
            repartir();
          };
          w.postMessage({ module, donnees: init });
          init = null;
        } catch (e) { annuler(e); }
      });
    }
    try { await Promise.all(Array.from({ length: nombre }, () => ajouter(donnees))); }
    catch (e) { terminer(e); throw e; }
    donnees = null;
    return { get nombre() { return membres.length; }, calculer, limiter, ajouter,
      fermer: () => terminer(new Error('Clair : équipe fermée')) };
  }
