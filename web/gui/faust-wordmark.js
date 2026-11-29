// Faust port: replaces the Cmajor wordmark of the original panel
// (gui/cmajor-wordmark.js) with a plain block-letter "FAUST", drawn on the
// same 100-unit-high grid so index.js lays it out unchanged.

/// The area of the path's coordinate space that the wordmark fills
export const wordmarkBounds = { x: 0, y: 0, width: 380, height: 100 };

export const wordmarkPath =
    "M0,0h60v18h-42v23h34v18h-34v41h-18z" +                       // F
    "M80,100V0h60v100h-18v-38h-24v38zM98,18v26h24v-26z" +          // A (with its hole)
    "M160,0h18v82h24v-82h18v100h-60z" +                            // U
    "M240,0h60v18h-42v23h42v59h-60v-18h42v-23h-42z" +              // S
    "M320,0h60v18h-21v82h-18v-82h-21z";                            // T
