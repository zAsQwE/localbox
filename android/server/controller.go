package main

import (
	"encoding/json"
	"fmt"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"time"
)

const controllerPrefix = "/localbox/controller/"
const controllerAssets = "/localbox/assets/"

type controllerBundle struct {
	Base, File, Version, Name string
	CSS                       []string
}

type controllerBranch struct {
	Name, Language string
	Bundles        map[string]controllerBundle
}

type controllerGame struct {
	Tag, Name string
	Features  []string
}

type controllerCatalog struct {
	root, logosCSS string
	files          map[string]string
	branches       []controllerBranch
	games          map[string]controllerGame
	english        map[string]string
}

var controller *controllerCatalog
var bundleTable = regexp.MustCompile(`\bbundles\s*:\s*\{((?:[^{}]|\{[^{}]*\})*)\}`)
var bundleEntry = regexp.MustCompile(`(?:^|,)\s*['"]?([\w@-]+)['"]?\s*:\s*\{([^{}]*)\}`)
var bundleField = regexp.MustCompile(`\b(file|base|version|customname)\s*:\s*["']([^"']*)["']`)
var bundleCSS = regexp.MustCompile(`\bcss\s*:\s*\[([^\]]*)\]`)
var quotedAsset = regexp.MustCompile(`["']([^"']+)["']`)
var englishGame = regexp.MustCompile(`\{name:"([^"\\]+)",tag:"([\w@-]+)"`)
var tvBranding = regexp.MustCompile(`\.logo(?:\[[^\]]+\])?\s*\{[^}]*?background-image:\s*url\((?:"data:image/svg\+xml,([^"]+)"|'data:image/svg\+xml,([^']+)')\)`)
var gamesBranding = regexp.MustCompile(`\.bottom-logo[^\{]*\{[^}]*?background-image:\s*url\(["']?(/[^)"']+)`)

// Read the distributed controller's manifests without running its JavaScript on the server.
func loadController(root string) *controllerCatalog {
	if root == "" || resolveClient(root, "play.html") == "" {
		return nil
	}
	manifestPath := filepath.Join(root, ".localbox-ru.json")
	info, err := os.Stat(manifestPath)
	if err != nil || !info.Mode().IsRegular() || info.Size() > 16<<20 {
		return nil
	}
	var manifest struct {
		Version int
		Files   map[string]string
		Owned   []string
		Catalog struct {
			Branches []controllerBranch
			Games    []controllerGame
		}
	}
	data, err := os.ReadFile(manifestPath)
	if err != nil || json.Unmarshal(data, &manifest) != nil || manifest.Version != 1 {
		return nil
	}
	c := &controllerCatalog{root: root, files: manifest.Files, games: make(map[string]controllerGame), english: make(map[string]string)}
	for _, game := range manifest.Catalog.Games {
		c.games[game.Tag] = game
	}
	for _, branch := range manifest.Catalog.Branches {
		branch.Language = "ru"
		c.branches = append(c.branches, branch)
	}
	owned := make(map[string]bool)
	for _, name := range manifest.Owned {
		owned[name] = true
	}
	en := controllerBranch{Name: "main", Language: "en", Bundles: make(map[string]controllerBundle)}
	entries, _ := os.ReadDir(root)
	for _, entry := range entries {
		name := entry.Name()
		if entry.IsDir() || owned[name] || (!strings.HasSuffix(name, ".js") && !strings.HasSuffix(name, ".mjs")) {
			continue
		}
		file := resolveClient(root, name)
		if info, err := os.Stat(file); err != nil || info.Size() > 16<<20 {
			continue
		}
		data, err := os.ReadFile(file)
		if err != nil {
			continue
		}
		for _, table := range bundleTable.FindAllSubmatch(data, -1) {
			for _, row := range bundleEntry.FindAllSubmatch(table[1], -1) {
				fields := make(map[string]string)
				for _, field := range bundleField.FindAllSubmatch(row[2], -1) {
					fields[string(field[1])] = string(field[2])
				}
				bundle := controllerBundle{Base: fields["base"], File: fields["file"], Version: fields["version"], Name: fields["customname"]}
				if css := bundleCSS.FindSubmatch(row[2]); css != nil {
					for _, match := range quotedAsset.FindAllSubmatch(css[1], -1) {
						bundle.CSS = append(bundle.CSS, string(match[1]))
					}
				}
				en.Bundles[string(row[1])] = bundle
			}
		}
		for _, name := range englishGame.FindAllSubmatch(data, -1) {
			c.english[string(name[2])] = string(name[1])
		}
	}
	c.branches = append(c.branches, en)
	connect := en.Bundles["@connect"]
	for _, style := range connect.CSS {
		if data, err := os.ReadFile(c.asset("en", connect.Base+"/"+style)); err == nil {
			c.logosCSS += string(data)
		}
	}
	return c
}

func (c *controllerCatalog) asset(language, path string) string {
	if path == "" || strings.HasPrefix(path, "/") || strings.ContainsAny(path, "?#") {
		return ""
	}
	candidates := layoutPaths(path)
	if language == "ru" {
		for _, item := range candidates {
			if alias := c.files[item]; alias != "" {
				if file := resolveClient(c.root, alias); file != "" {
					return file
				}
			}
		}
	}
	for _, item := range candidates {
		if file := resolveClient(c.root, item); file != "" {
			return file
		}
	}
	return ""
}

func (c *controllerCatalog) available(b controllerBundle, language string) bool {
	if b.Base == "" || b.File == "" || c.asset(language, b.Base+"/"+b.File) == "" {
		return false
	}
	for _, css := range b.CSS {
		if c.asset(language, b.Base+"/"+css) == "" {
			return false
		}
	}
	return true
}

type controllerRoom struct {
	Code, AppTag, AppID            string
	Exists, Connected              bool
	Locked, Full, Audience, Secret bool
	MaxPlayers, Players            int
}

func lookupControllerRoom(code string) controllerRoom {
	engineMu.Lock()
	defer engineMu.Unlock()
	r := getRoom(code)
	if r == nil {
		return controllerRoom{}
	}
	return controllerRoom{Code: r.code, AppTag: r.appTag, AppID: r.appID, Exists: true, Connected: r.host != nil && r.host.connected,
		Locked: r.locked, Full: r.isFull(), Audience: r.audienceEnabled, Secret: r.password != "", MaxPlayers: r.maxPlayers, Players: r.playerCount()}
}

func serveController(w http.ResponseWriter, req *http.Request) bool {
	c := controller
	if c == nil || req.Method != http.MethodGet {
		return false
	}
	path := req.URL.Path
	if language, asset, ok := strings.Cut(strings.TrimPrefix(path, controllerAssets), "/"); strings.HasPrefix(path, controllerAssets) && ok {
		if language == "en" || language == "ru" {
			if file := c.asset(language, asset); file != "" && serveClientFile(w, req, file, controllerAssets+language+"/") {
				return true
			}
		}
		http.NotFound(w, req)
		return true
	}
	if !strings.HasPrefix(path, controllerPrefix) {
		return false
	}
	w.Header().Set("Cache-Control", "no-store")
	route := strings.TrimPrefix(path, controllerPrefix)
	switch route {
	case "", "app.js", "style.css", "play.js", "play":
		file := route
		if route == "" {
			file = "index.html"
		} else if route == "play" {
			file = "play.html"
		}
		if file := resolveClient(c.root, file); file != "" && serveClientFile(w, req, file, "") {
			return true
		}
	case "language.js":
		w.Header().Set("Content-Type", "application/javascript; charset=utf-8")
		fmt.Fprint(w, `window.__LOCALBOX_CONTROLLER_CONFIG__={"language":"ru"};`)
		return true
	case "events":
		w.Header().Set("Content-Type", "text/event-stream")
		fmt.Fprint(w, "retry: 60000\ndata: {\"language\":\"ru\"}\n\n")
		return true
	case "branding/tv.svg":
		if match := tvBranding.FindStringSubmatch(c.logosCSS); match != nil {
			if svg, err := url.PathUnescape(firstText(match[1], match[2])); err == nil {
				w.Header().Set("Content-Type", "image/svg+xml")
				w.Header().Set("X-Content-Type-Options", "nosniff")
				fmt.Fprint(w, svg)
				return true
			}
		}
	case "branding/games.svg":
		if match := gamesBranding.FindStringSubmatch(c.logosCSS); match != nil {
			if file := c.asset("en", strings.TrimPrefix(match[1], "/")); file != "" && serveClientFile(w, req, file, "") {
				return true
			}
		}
	case "bundle":
		c.bundleResponse(w, lookupControllerRoom(req.URL.Query().Get("code")), req.URL.Query().Get("variant"))
		return true
	default:
		if code, ok := strings.CutPrefix(route, "rooms/"); ok {
			if code, events := strings.CutSuffix(code, "/events"); events {
				controllerPresence(w, req, code)
			} else {
				c.roomResponse(w, lookupControllerRoom(code))
			}
			return true
		}
	}
	http.NotFound(w, req)
	return true
}

func controllerPresence(w http.ResponseWriter, req *http.Request, code string) {
	flusher, ok := w.(http.Flusher)
	if !ok || code == "" || len(code) > 96 {
		http.Error(w, "Invalid room code", http.StatusBadRequest)
		return
	}
	w.Header().Set("Content-Type", "text/event-stream")
	ticker := time.NewTicker(time.Second)
	defer ticker.Stop()
	for {
		room := lookupControllerRoom(code)
		if _, err := fmt.Fprintf(w, "data: {\"exists\":%t,\"hostConnected\":%t}\n\n", room.Exists, room.Connected); err != nil {
			return
		}
		flusher.Flush()
		select {
		case <-req.Context().Done():
			return
		case <-ticker.C:
		}
	}
}

func (c *controllerCatalog) roomResponse(w http.ResponseWriter, room controllerRoom) {
	if !room.Exists {
		writeJSON(w, http.StatusNotFound, map[string]string{"error": "Такой комнаты пока нет. Проверьте код на экране игры."})
		return
	}
	if !room.Connected {
		writeJSON(w, http.StatusGone, map[string]string{"error": "Хост вышел из комнаты."})
		return
	}
	variants := []map[string]any{}
	for _, branch := range c.branches {
		if bundle, ok := branch.Bundles[room.AppTag]; ok {
			id := branch.Language + ":" + branch.Name
			label := branch.Name
			if id == "ru:main" {
				label = "Основной перевод · Русский"
			}
			variants = append(variants, map[string]any{"id": id, "label": label, "name": bundle.Name,
				"language": branch.Language, "available": c.available(bundle, branch.Language)})
		}
	}
	writeJSON(w, http.StatusOK, map[string]any{"code": room.Code, "appTag": room.AppTag, "appId": room.AppID,
		"name": firstText(c.games[room.AppTag].Name, c.english[room.AppTag], room.AppTag), "english": firstText(c.english[room.AppTag], room.AppTag),
		"full": room.Full, "locked": room.Locked, "audienceEnabled": room.Audience, "password": room.Secret,
		"maxPlayers": room.MaxPlayers, "playerCount": room.Players, "variants": variants})
}

func (c *controllerCatalog) bundleResponse(w http.ResponseWriter, room controllerRoom, variant string) {
	if !room.Connected {
		writeJSON(w, http.StatusGone, map[string]string{"error": "Хост вышел из комнаты."})
		return
	}
	for _, branch := range c.branches {
		bundle, ok := branch.Bundles[room.AppTag]
		if !ok || branch.Language+":"+branch.Name != variant || !c.available(bundle, branch.Language) {
			continue
		}
		base := controllerAssets + branch.Language + "/" + bundle.Base + "/"
		css := make([]string, 0, len(bundle.CSS))
		for _, style := range bundle.CSS {
			css = append(css, base+style)
		}
		game := c.games[room.AppTag]
		features := game.Features
		if features == nil {
			features = []string{}
		}
		writeJSON(w, http.StatusOK, map[string]any{"script": base + bundle.File, "css": css, "version": bundle.Version,
			"language": branch.Language, "game": map[string]any{"appTag": room.AppTag, "appId": room.AppID, "code": room.Code,
				"locale": branch.Language, "features": features, "name": firstText(bundle.Name, game.Name, c.english[room.AppTag], room.AppTag)}})
		return
	}
	writeJSON(w, http.StatusNotFound, map[string]string{"error": "Этот перевод или мод не установлен."})
}

func firstText(values ...string) string {
	for _, value := range values {
		if value != "" {
			return value
		}
	}
	return ""
}
