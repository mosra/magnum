/*
    This file is part of Magnum.

    Copyright © 2010, 2011, 2012, 2013, 2014, 2015, 2016, 2017, 2018, 2019,
                2020, 2021, 2022, 2023, 2024, 2025, 2026
              Vladimír Vondruš <mosra@centrum.cz>

    Permission is hereby granted, free of charge, to any person obtaining a
    copy of this software and associated documentation files (the "Software"),
    to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense,
    and/or sell copies of the Software, and to permit persons to whom the
    Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included
    in all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
    THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
    FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
    DEALINGS IN THE SOFTWARE.
*/

"use strict";

function createMagnumModule(init) {
    const module = Object.assign({}, Module);

    Object.assign(module, {
        preRun: [],
        postRun: [],

        arguments: [],

        printErr: function(_message) {
            if(module.log) {
                module.log.innerHTML += Array.prototype.slice.call(arguments).join(' ')
                    .replace(/[\"&<>]/g, function (a) {
                        return { '"': '&quot;', '&': '&amp;', '<': '&lt;', '>': '&gt;' }[a];
                    }) + '\n';
            }
        },

        print: function(_message) {
            if(module.log) {
                module.log.innerHTML += Array.prototype.slice.call(arguments).join(' ')
                    .replace(/[\"&<>]/g, function (a) {
                        return { '"': '&quot;', '&': '&amp;', '<': '&lt;', '>': '&gt;' }[a];
                    }) + '\n';
            }
        },

        /* onAbort not handled here, as the output is printed directly on the page */

        canvas: document.getElementById('canvas'),
        status: document.getElementById('status'),
        statusDescription: document.getElementById('status-description'),
        log: document.getElementById('log'),

        setStatus: function(message) {
            /* As of Emscripten 6.0.1 and https://github.com/emscripten-core/emscripten/pull/27121
               monitorRunDependencies() isn't called anymore for some reason
               (and thus the total dependency count stays zero), and the only
               way to know loading finished in order to unhide the log <pre> is
               when setStatus() is called with an empty message. No note about
               any of this in the changelog so I suppose it's a regression, but
               nobody cares, and I'm tired so I won't care either. */
            if(!module.totalDependencies && !message && module.log)
                module.log.style.display = 'block';

            if(module.status)
                module.status.innerHTML = message;
        },

        /* Unlike everything else, this is called only from
           monitorRunDependencies(), never by Emscripten itself so it shouldn't
           be listed in INCOMING_MODULE_JS_API (and putting it there would
           cause a linker warning) */
        setStatusDescription: function(message) {
            if(module.statusDescription)
                module.statusDescription.innerHTML = message;
        },

        totalDependencies: 0,

        monitorRunDependencies: function(left) {
            module.totalDependencies = Math.max(module.totalDependencies, left);

            if(left) {
                module.setStatus('Downloading...');
                module.setStatusDescription((module.totalDependencies - left) + ' / ' + module.totalDependencies);
            } else {
                module.setStatus('Download complete');
                module.setStatusDescription('');
                module.log.style.display = 'block';
            }
        }
    });

    /* Parse arguments, e.g. /app/?foo=bar&fizz&buzz=3 goes to the app as
       ['--foo', 'bar', '--fizz', '--buzz', '3'] */
    const args = decodeURIComponent(window.location.search.substr(1)).trim().split('&');
    for(let i = 0; i != args.length; ++i) {
        let j = args[i].indexOf('=');
        /* Key + value */
        if(j != -1) {
            module.arguments.push('--' + args[i].substring(0, j));
            module.arguments.push(args[i].substring(j + 1));

        /* Just key */
        } else module.arguments.push('--' + args[i]);
    }

    Object.assign(module, init);

    module.setStatus("Downloading...");
    if(module.log)
        module.log.style.display = 'none';

    return module;
}

/* Default global Module object */
var Module = createMagnumModule();

/* UMD export */
if(typeof exports === 'object' && typeof module === 'object') /* CommonJS/Node */
    module.exports = createMagnumModule;
else if(typeof define === 'function' && define['amd']) /* AMD */
    define([], function() { return createMagnumModule; });
else if(typeof exports === 'object') /* CommonJS strict */
    exports["createMagnumModule"] = createMagnumModule;
