"use strict";

// Downloaded controllers are external assets. Apply compatibility fixes when
// serving them so reinstalling or updating a client keeps these fixes in place.
module.exports = function patchController(source, urlPath) {
    const game = urlPath.split("?")[0].match(/^\/main\/(pp6|tjsp)[/-]triviadeath2\/[^/]+\.m?js$/);
    if (!game) return source;

    if (game[1] === "pp6") {
        // Marionette delegates clicks to .button. target can be a span or image
        // inside it; currentTarget is the button carrying data-action.
        return source.replace(
            /(onClick\s*\(\s*([\w$]+)\s*\)\s*\{\s*const\s+([\w$]+)\s*=\s*[\w$]+\(\s*\2)\.target(\s*\)\.data\(["']action["']\);?\s*this\.triggerMethod\(`button:\$\{\3\}`)/g,
            "$1.currentTarget$4"
        );
    }

    // Party Starter reuses Choices across phases. A new response/count-group
    // key starts another vote, even when the prompt text has not changed.
    return source.replace(
        /watch:\s*\{\s*(["'])player\.prompt\1:\s*function\s*\(\)\s*\{\s*this\.selected\s*=\s*\[\];?\s*\}\s*\}/g,
        'watch:{"player.prompt":function(){this.selected=[]},' +
        '"player.responseKey":function(){this.selected=[];this.hasSubmitted=false},' +
        '"player.countGroupKey":function(){this.selected=[];this.hasSubmitted=false}}'
    );
};
