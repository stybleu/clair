package clair.studio;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import android.webkit.JavascriptInterface;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;

/*
 * V0.82.1 : la fenetre d'un programme gui de Clair, en plein ecran, sans les barres de Chrome.
 *
 * Un programme gui lance dans Termux ouvre sa page ici :
 *   am start -n clair.studio/.Fenetre -a android.intent.action.VIEW -d http://127.0.0.1:PORT/CLE/
 * (src/clair_gui_rt.c ; sans cette activite, il ouvre Chrome). L'adresse n'est pas gardee : celle du Studio
 * (activite Studio) ne change pas. La page appelle ClairFenetre.fin() a la fin du programme : la fenetre se
 * ferme et Termux revient. Le bouton retour la ferme aussi ; la page s'en va, le programme le sait.
 *
 * Comme dans Studio.java : aucune classe anonyme ni interne non statique (le d8 de Termux), et rien au-dela
 * de l'API 28 de l'android.jar de Termux.
 */
public class Fenetre extends Activity {
    WebView vue;

    @Override
    protected void onCreate(Bundle etat) {
        super.onCreate(etat);
        Window w = getWindow();
        w.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        vue = new WebView(this);
        vue.setBackgroundColor(Color.BLACK);
        setContentView(vue);
        pleinEcran();
        WebSettings s = vue.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setAllowFileAccess(false);
        s.setAllowContentAccess(false);
        s.setSupportMultipleWindows(false);
        s.setMediaPlaybackRequiresUserGesture(false);
        vue.addJavascriptInterface(new Pont(this), "ClairFenetre");
        vue.setWebViewClient(new WebViewClient());     // les liens restent dans la fenetre
        if (!ouvrir(getIntent())) finish();
    }

    // la barre d'etat et les boutons d'Android caches ; ils reviennent d'un glissement depuis le bord
    void pleinEcran() {
        vue.setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    static boolean locale(Uri u) {
        if (u == null) return false;
        String h = u.getHost();
        return "http".equals(u.getScheme()) && ("127.0.0.1".equals(h) || "localhost".equals(h));
    }

    boolean ouvrir(Intent i) {
        Uri u = i == null ? null : i.getData();
        if (!locale(u)) return false;
        vue.loadUrl(u.toString());
        return true;
    }

    @Override
    protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        setIntent(i);
        ouvrir(i);
    }

    @Override
    public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) pleinEcran();
    }

    @Override
    protected void onResume() {
        super.onResume();
        vue.onResume();
    }

    @Override
    protected void onPause() {
        super.onPause();
        vue.onPause();
    }

    // la page s'en va (le programme recoit la fin de la fenetre), puis la fenetre se ferme
    void fermer() {
        if (vue != null) vue.loadUrl("about:blank");
        finish();
    }

    @Override
    public void onBackPressed() {
        fermer();
    }

    @Override
    protected void onDestroy() {
        if (vue != null) vue.destroy();
        vue = null;
        super.onDestroy();
    }

    // ce que la page peut demander : fermer la fenetre (le programme est fini)
    static final class Pont {
        final Fenetre f;

        Pont(Fenetre f) {
            this.f = f;
        }

        @JavascriptInterface
        public void fin() {
            f.runOnUiThread(new Fin(f));
        }
    }

    static final class Fin implements Runnable {
        final Fenetre f;

        Fin(Fenetre f) {
            this.f = f;
        }

        @Override
        public void run() {
            if (!f.isFinishing()) f.finish();
        }
    }
}
