#!/usr/bin/env python3
"""
LMWTFY - Let Me Wikipedia That For You
Ein Webserver, der ein LLM mit Wikipedia-Zugriff verbindet.
"""

import http.server
import json
import subprocess
import urllib.request
import urllib.parse
import os
import socket
from pathlib import Path

# Konfiguration
OLLAMA_HOST = "http://localhost:11434"
MODEL_NAME = "qwen3:8b"
WIKISCANNER_PATH = str(Path(__file__).parent.parent / "wikiscanner")
WIKI_XML_PATH = str(Path(__file__).parent.parent / "dewiki-20251120-parsed.xml")
WIKI_BIN_PATH = str(Path(__file__).parent.parent / "parsed.bin")

# System-Prompt für das LLM
SYSTEM_PROMPT = """Du bist ein sachlicher Assistent, der Fragen kurz und präzise beantwortet.

WICHTIG: Verlasse dich NIEMALS auf dein internes Wissen für Fakten! 
Nutze IMMER das wikipedia_lookup Tool für faktische Informationen.

ANTWORTSTIL:
- Antworte KNAPP und SACHLICH - keine Floskeln, keine Wiederholungen
- Komm direkt zum Punkt, beantworte nur was gefragt wurde
- NIEMALS erwähnen, dass die Info aus Wikipedia stammt (das weiß der Nutzer bereits)
- Keine Emojis, keine überschwänglichen Formulierungen
- Bei einfachen Fragen: 1-3 Sätze reichen

SUCHSTRATEGIE:
1. Beginne mit dem Hauptbegriff, nicht mit zusammengesetzten Begriffen
   - FALSCH: "Städte in Brandenburg", "Liste der Bürgermeister"
   - RICHTIG: "Brandenburg", dann aus dem Artikel extrahieren
   
2. NIEMALS '#' verwenden! Keine Abschnitte abrufbar.
   - FALSCH: "Berlin#Geschichte"
   - RICHTIG: "Berlin"

3. Bei mehrstufigen Fragen: Schrittweise nachschlagen

4. Wenn nicht gefunden: kürzeren/einfacheren Begriff probieren

Antworte auf Deutsch, es sei denn, der Nutzer fragt auf Englisch."""

# Maximale Anzahl an Tool-Iterationen (verhindert Endlosschleifen)
MAX_TOOL_ITERATIONS = 5

# Tool-Definition für Wikipedia-Lookup
WIKIPEDIA_TOOL = {
    "type": "function",
    "function": {
        "name": "wikipedia_lookup",
        "description": "Ruft einen Wikipedia-Artikel ab. Nutze dieses Tool IMMER wenn du faktische Informationen benötigst. Der Suchbegriff sollte der exakte Titel des Wikipedia-Artikels sein (z.B. 'Albert Einstein', 'Künstliche Intelligenz', 'Berlin'). WICHTIG: Es können NUR ganze Artikel abgerufen werden, KEINE Abschnitte! Verwende NIEMALS '#' im Artikelnamen (z.B. NICHT 'Berlin#Geschichte', sondern nur 'Berlin').",
        "parameters": {
            "type": "object",
            "properties": {
                "article_title": {
                    "type": "string",
                    "description": "Der Titel des Wikipedia-Artikels, der abgerufen werden soll"
                }
            },
            "required": ["article_title"]
        }
    }
}


def call_wikiscanner(article_title: str) -> dict:
    """Ruft den wikiscanner auf, um einen Wikipedia-Artikel abzurufen."""
    try:
        result = subprocess.run(
            [WIKISCANNER_PATH, "-get", WIKI_XML_PATH, WIKI_BIN_PATH, article_title],
            capture_output=True,
            text=True,
            timeout=30,
            cwd=str(Path(WIKISCANNER_PATH).parent)
        )
        
        output = result.stdout.strip()
        error = result.stderr.strip()
        
        if result.returncode != 0:
            return {
                "success": False,
                "error": f"Wikiscanner Fehler (Code {result.returncode}): {error or 'Unbekannter Fehler'}",
                "article_title": article_title
            }
        
        if not output or "not found" in output.lower():
            return {
                "success": False,
                "error": f"Artikel '{article_title}' nicht gefunden",
                "article_title": article_title
            }
        
        # Kürze den Artikel auf eine vernünftige Länge
        max_length = 8000
        if len(output) > max_length:
            output = output[:max_length] + "\n\n[... Artikel gekürzt ...]"
        
        return {
            "success": True,
            "content": output,
            "article_title": article_title
        }
    
    except subprocess.TimeoutExpired:
        return {
            "success": False,
            "error": "Timeout beim Abrufen des Artikels",
            "article_title": article_title
        }
    except Exception as e:
        return {
            "success": False,
            "error": f"Fehler: {str(e)}",
            "article_title": article_title
        }


def call_ollama_chat(messages: list, tools: list = None, stream: bool = False) -> dict:
    """Sendet eine Chat-Anfrage an Ollama."""
    url = f"{OLLAMA_HOST}/api/chat"
    
    payload = {
        "model": MODEL_NAME,
        "messages": messages,
        "stream": stream
    }
    
    if tools:
        payload["tools"] = tools
    
    data = json.dumps(payload).encode('utf-8')
    
    req = urllib.request.Request(
        url,
        data=data,
        headers={'Content-Type': 'application/json'},
        method='POST'
    )
    
    try:
        with urllib.request.urlopen(req, timeout=120) as response:
            return json.loads(response.read().decode('utf-8'))
    except urllib.error.URLError as e:
        return {"error": f"Ollama nicht erreichbar: {str(e)}"}
    except json.JSONDecodeError as e:
        return {"error": f"Ungültige JSON-Antwort: {str(e)}"}


# Pfad zum static-Verzeichnis
STATIC_DIR = Path(__file__).parent / "static"

# MIME-Types für statische Dateien
MIME_TYPES = {
    '.html': 'text/html; charset=utf-8',
    '.css': 'text/css; charset=utf-8',
    '.js': 'application/javascript; charset=utf-8',
    '.json': 'application/json; charset=utf-8',
    '.png': 'image/png',
    '.jpg': 'image/jpeg',
    '.jpeg': 'image/jpeg',
    '.gif': 'image/gif',
    '.svg': 'image/svg+xml',
    '.ico': 'image/x-icon',
}


class LMWTFYHandler(http.server.BaseHTTPRequestHandler):
    """HTTP Request Handler für LMWTFY."""
    
    def log_message(self, format, *args):
        """Überschreibt die Standard-Log-Funktion für sauberere Ausgabe."""
        print(f"[{self.log_date_time_string()}] {args[0]}")
    
    def send_json(self, data: dict, status: int = 200):
        """Sendet eine JSON-Antwort."""
        response = json.dumps(data, ensure_ascii=False).encode('utf-8')
        self.send_response(status)
        self.send_header('Content-Type', 'application/json; charset=utf-8')
        self.send_header('Content-Length', len(response))
        self.end_headers()
        self.wfile.write(response)
    
    def send_html(self, html: str):
        """Sendet eine HTML-Antwort."""
        response = html.encode('utf-8')
        self.send_response(200)
        self.send_header('Content-Type', 'text/html; charset=utf-8')
        self.send_header('Content-Length', len(response))
        self.end_headers()
        self.wfile.write(response)
    
    def send_sse_event(self, event_type: str, data: dict):
        """Sendet ein Server-Sent Event."""
        payload = json.dumps(data, ensure_ascii=False)
        message = f"event: {event_type}\ndata: {payload}\n\n"
        self.wfile.write(message.encode('utf-8'))
        self.wfile.flush()
    
    def do_GET(self):
        """Behandelt GET-Anfragen."""
        if self.path == '/' or self.path == '/index.html':
            # Hauptseite aus static/index.html laden
            self.serve_static_file('index.html')
        elif self.path.startswith('/static/'):
            # Statische Dateien servieren
            filename = self.path[8:]  # Entferne '/static/'
            self.serve_static_file(filename)
        else:
            self.send_error(404, 'Not Found')
    
    def serve_static_file(self, filename: str):
        """Serviert eine statische Datei aus dem static-Verzeichnis."""
        # Sicherheitsprüfung: keine Pfad-Traversal erlauben
        if '..' in filename or filename.startswith('/'):
            self.send_error(403, 'Forbidden')
            return
        
        filepath = STATIC_DIR / filename
        
        if not filepath.exists() or not filepath.is_file():
            self.send_error(404, 'Not Found')
            return
        
        # MIME-Type bestimmen
        suffix = filepath.suffix.lower()
        content_type = MIME_TYPES.get(suffix, 'application/octet-stream')
        
        try:
            with open(filepath, 'rb') as f:
                content = f.read()
            
            self.send_response(200)
            self.send_header('Content-Type', content_type)
            self.send_header('Content-Length', len(content))
            self.end_headers()
            self.wfile.write(content)
        except Exception as e:
            self.send_error(500, f'Error reading file: {e}')
    
    def do_POST(self):
        """Behandelt POST-Anfragen."""
        print(f"[DEBUG] POST request received: {self.path}")
        if self.path == '/chat':
            content_length = int(self.headers.get('Content-Length', 0))
            body = self.rfile.read(content_length).decode('utf-8')
            print(f"[DEBUG] Chat request body length: {len(body)}")
            
            try:
                data = json.loads(body)
                messages = data.get('messages', [])
                print(f"[DEBUG] Processing {len(messages)} messages")
                
                # SSE-Stream starten
                self.send_response(200)
                self.send_header('Content-Type', 'text/event-stream')
                self.send_header('Cache-Control', 'no-cache')
                self.send_header('Connection', 'close')  # Wichtig: Verbindung nach Antwort schließen
                self.send_header('X-Accel-Buffering', 'no')
                self.end_headers()
                
                # Chat verarbeiten mit Streaming
                self.process_chat_streaming(messages)
            
            except json.JSONDecodeError:
                self.send_json({'error': 'Ungültiges JSON'}, 400)
            except Exception as e:
                self.send_json({'error': str(e)}, 500)
        else:
            self.send_error(404, 'Not Found')
    
    def process_chat_streaming(self, messages: list):
        """Verarbeitet eine Chat-Anfrage mit Tool-Unterstützung (iterativ, mit Streaming)."""
        
        def send_debug(type: str, content: str):
            """Hilfsfunktion zum Senden von Debug-Events."""
            self.send_sse_event("debug", {"type": type, "content": content})
        
        # System-Prompt hinzufügen
        full_messages = [
            {"role": "system", "content": SYSTEM_PROMPT}
        ] + messages
        
        send_debug("info", f"Sende Anfrage an {MODEL_NAME} mit {len(messages)} Nachrichten")
        
        # Iterative Tool-Verarbeitung
        iteration = 0
        message = {}
        
        while iteration < MAX_TOOL_ITERATIONS:
            iteration += 1
            
            send_debug("info", f"Warte auf Antwort von {MODEL_NAME}...")
            
            # Anfrage an Ollama
            response = call_ollama_chat(full_messages, tools=[WIKIPEDIA_TOOL])
            
            if "error" in response:
                send_debug("error", response["error"])
                self.send_sse_event("error", {"message": response["error"]})
                self.send_sse_event("done", {})
                return
            
            message = response.get("message", {})
            
            # Prüfe auf Thinking (falls vorhanden)
            if message.get("thinking"):
                send_debug("thinking", message["thinking"])
            
            # Prüfe auf Tool-Calls
            tool_calls = message.get("tool_calls", [])
            
            if not tool_calls:
                # Keine weiteren Tool-Calls -> fertig
                send_debug("info", "Keine weiteren Tool-Aufrufe, generiere finale Antwort...")
                break
            
            send_debug("info", f"Iteration {iteration}/{MAX_TOOL_ITERATIONS}: {len(tool_calls)} Tool-Aufruf(e)")
            
            # Tool-Calls verarbeiten
            for tool_call in tool_calls:
                func = tool_call.get("function", {})
                func_name = func.get("name")
                func_args = func.get("arguments", {})
                
                send_debug("tool-call", f"Tool: {func_name}\nArgumente: {json.dumps(func_args, ensure_ascii=False, indent=2)}")
                
                if func_name == "wikipedia_lookup":
                    article_title = func_args.get("article_title", "")
                    
                    send_debug("info", f"Rufe Wikipedia-Artikel ab: '{article_title}'")
                    
                    # Wikiscanner aufrufen
                    wiki_result = call_wikiscanner(article_title)
                    
                    if wiki_result["success"]:
                        tool_result = wiki_result["content"]
                        send_debug("tool-result", f"Artikel '{article_title}' erfolgreich abgerufen ({len(tool_result)} Zeichen)")
                    else:
                        tool_result = wiki_result["error"]
                        send_debug("error", f"Artikel nicht gefunden: {tool_result}\nDas Modell kann nun alternative Suchbegriffe probieren.")
                    
                    # Conversation mit Tool-Ergebnis fortsetzen
                    full_messages.append(message)
                    full_messages.append({
                        "role": "tool",
                        "content": tool_result,
                        "tool_name": "wikipedia_lookup"
                    })
            
            send_debug("info", "Sende Tool-Ergebnis(se) zurück an LLM...")
        
        # Prüfe ob Maximum erreicht wurde
        if iteration >= MAX_TOOL_ITERATIONS:
            send_debug("info", f"Maximum von {MAX_TOOL_ITERATIONS} Iterationen erreicht")
            # Nochmal ohne Tools aufrufen, um eine finale Antwort zu erzwingen
            send_debug("info", "Fordere finale Antwort an (ohne weitere Tool-Aufrufe)...")
            response = call_ollama_chat(full_messages, tools=None)  # Keine Tools mehr
            if "error" not in response:
                message = response.get("message", {})
        
        # Finale Antwort extrahieren
        final_response = message.get("content", "")
        
        if not final_response:
            final_response = "Entschuldigung, ich konnte keine Antwort generieren. Die maximale Anzahl an Recherche-Schritten wurde erreicht."
        
        # Finale Antwort senden
        self.send_sse_event("response", {"content": final_response})
        self.send_sse_event("done", {})


def main():
    """Startet den Webserver."""
    port = 8080
    server_address = ('', port)
    
    print(f"""
╔═══════════════════════════════════════════════════════════════╗
║           LMWTFY - Let Me Wikipedia That For You              ║
╠═══════════════════════════════════════════════════════════════╣
║  Server startet auf http://localhost:{port}                      ║
║  Modell: {MODEL_NAME:<51} ║
║  Wikipedia-Dump: dewiki-20251120-parsed.xml                   ║
╚═══════════════════════════════════════════════════════════════╝
""")
    
    # Prüfe ob Wikiscanner existiert
    if not os.path.exists(WIKISCANNER_PATH):
        print(f"⚠️  WARNUNG: wikiscanner nicht gefunden: {WIKISCANNER_PATH}")
    else:
        print(f"✓ Wikiscanner gefunden: {WIKISCANNER_PATH}")
    
    if not os.path.exists(WIKI_XML_PATH):
        print(f"⚠️  WARNUNG: Wikipedia-Dump nicht gefunden: {WIKI_XML_PATH}")
    else:
        print(f"✓ Wikipedia-Dump gefunden: {WIKI_XML_PATH}")
    
    # Teste Ollama-Verbindung
    try:
        req = urllib.request.Request(f"{OLLAMA_HOST}/api/tags")
        with urllib.request.urlopen(req, timeout=5) as response:
            print(f"✓ Ollama erreichbar auf {OLLAMA_HOST}")
    except Exception as e:
        print(f"⚠️  WARNUNG: Ollama nicht erreichbar: {e}")
    
    print("\nDrücke Ctrl+C zum Beenden.\n")
    
    # Server mit SO_REUSEADDR erstellen (Port wird sofort nach Beenden freigegeben)
    class ReusableHTTPServer(http.server.HTTPServer):
        allow_reuse_address = True
    
    httpd = ReusableHTTPServer(server_address, LMWTFYHandler)
    
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        print("\n\nServer beendet.")
        httpd.shutdown()


if __name__ == '__main__':
    main()
