package main

import (
	"context"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestUnifiedControllerRoomBundleAndAssets(t *testing.T) {
	root := t.TempDir()
	files := map[string]string{
		"index.html": `<script src="/localbox/controller/app.js"></script>`,
		"play.html":  `<script src="/localbox/controller/play.js"></script>`,
		"app.js":     `const fixture = true;`,
		".localbox-ru.json": `{"version":1,"files":{"main/pp1-fibbage/assets/logo.svg":"main/pp1/fibbage/assets/russian.svg"},` +
			`"catalog":{"games":[{"tag":"fibbage","name":"Бредовуха"}],"branches":[{"name":"main","bundles":{"fibbage":{"base":"main/pp1/fibbage","file":"script.js","css":[]}}}]}}`,
		"build.js":                            `const catalog={main:{sha:"fixture",bundles:{lead:{file:"no.js",base:"main/no-game"},fibbage:{file:"entry.js",css:["assets/style.css"],base:"main/pp1-fibbage",version:"1"}}}};const games=[{name:"Fibbage",tag:"fibbage"}];`,
		"main/pp1/fibbage/script.js":          `const logo = "/main/pp1-fibbage/assets/logo.svg";`,
		"main/pp1/fibbage/assets/russian.svg": `<svg id="translated"/>`,
		"main/pp1-fibbage/entry.js":           `const logo = "/main/pp1-fibbage/assets/logo.svg";`,
		"main/pp1-fibbage/assets/style.css":   `@import url("https://fonts.googleapis.com/css?family=Open"); .logo { background:url(/main/pp1-fibbage/assets/logo.svg) }`,
		"main/pp1-fibbage/assets/logo.svg":    `<svg id="original"/>`,
	}
	for name, data := range files {
		file := filepath.Join(root, name)
		if err := os.MkdirAll(filepath.Dir(file), 0700); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(file, []byte(data), 0600); err != nil {
			t.Fatal(err)
		}
	}
	controller = loadController(root)
	if controller == nil {
		t.Fatal("controller manifest was not loaded")
	}
	room := &Room{code: "TEST", appTag: "fibbage", maxPlayers: 8, host: &Player{connected: true}}
	rooms[room.code] = room
	t.Cleanup(func() { controller = nil; delete(rooms, room.code) })
	check := func(path string, status int, contains string) string {
		t.Helper()
		res := httptest.NewRecorder()
		rootHandler(res, httptest.NewRequest("GET", "http://localhost"+path, nil))
		body := res.Body.String()
		if res.Code != status || !strings.Contains(body, contains) {
			t.Fatalf("%s: %d %q", path, res.Code, body)
		}
		return body
	}
	check("/localbox/controller/app.js", 200, "const fixture")
	check("/localbox/controller/play", 200, "/localbox/controller/play.js")
	roomInfo := check("/localbox/controller/rooms/TEST", 200, `"name":"Бредовуха"`)
	for _, value := range []string{`"english":"Fibbage"`, `"id":"ru:main"`, `"id":"en:main"`} {
		if !strings.Contains(roomInfo, value) {
			t.Fatal(roomInfo)
		}
	}
	check("/localbox/controller/bundle?code=TEST&variant=en:main", 200, "/localbox/assets/en/main/pp1-fibbage/entry.js")
	check("/localbox/controller/bundle?code=TEST&variant=ru:main", 200, "/localbox/assets/ru/main/pp1/fibbage/script.js")
	check("/localbox/assets/ru/main/pp1-fibbage/assets/logo.svg", 200, "translated")
	check("/localbox/assets/en/main/pp1-fibbage/assets/logo.svg", 200, "original")
	css := check("/localbox/assets/en/main/pp1-fibbage/assets/style.css", 200, "/localbox/assets/en/main/pp1-fibbage/assets/logo.svg")
	if strings.Contains(css, "fonts.googleapis.com") {
		t.Fatal(css)
	}
	check("/localbox/assets/ru/.localbox-ru.json", 404, "404")
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	res := httptest.NewRecorder()
	rootHandler(res, httptest.NewRequest("GET", "http://localhost/localbox/controller/rooms/TEST/events", nil).WithContext(ctx))
	if !strings.Contains(res.Body.String(), `"hostConnected":true`) {
		t.Fatal(res.Body.String())
	}
	room.host.connected = false
	check("/localbox/controller/rooms/TEST", 410, "Хост вышел")
	check("/localbox/controller/bundle?code=TEST&variant=ru:main", 410, "Хост вышел")
}
