# Where the camera lands after a mouse reversal

[Windows gameplay, 21 seconds](openjkdf2-mouse.mp4) · [JKWeb in Chrome, 18 seconds](jkweb-mouse.mp4) · [Measurements on the other builds](../README.md)

The dashed guides and magnified crops are fixed to the initial image. Angles are horizontal camera offsets from the start, rounded to three decimals in the videos. The footage uses actual game frames synchronized by update number or input event, with pauses added for reading. There are no generated intermediate views. The recordings measure movement and return error. They cannot measure physical mouse feel or display latency.

## Windows

[Capture builds](https://github.com/CodaLilitari/OpenJKDF2-MotS-Fixes/actions/runs/48954905838) add scripted SDL mouse events, camera logging and pre-swap screenshots to each source. The controls use fixed 150 Hz physics. The capture ran at about 58 rendered frames per second. Each pair uses matching reports every fourth update and shows every second rendered update at 30 fps plus holds. The two runs are independent. Timing and the number of physics steps can vary, so the exact loss on the old path varies too.

| Level and movement | Source | At turn | After return |
| --- | --- | ---: | ---: |
| Nar Shaddaa, 20 × ¼ count | master 08ebbaa0 | 0.000° | 0.000° |
| Nar Shaddaa, same input | #545 208c9363 | 0.856° | −1.143° |
| Nar Shaddaa, same input | #545 + #550 915a946b | 2.000° | under 0.00002° |
| Rebel Base, 20 × 1 count | master 08ebbaa0 | 8.281° | −1.141° |
| Rebel Base, same input | #545 + #550 915a946b | 9.424° | under 0.00001° |

On master a zero return for fractional reports means that the camera never moved. The combined test applies the #550 engine change to #545. Its results do not describe either standalone PR or an installed release. The last commit in #550 expands tests only. No experimental camera preview is enabled. The fixed-step camera can still repeat headings at high FPS, and the third-person animation remains under review.

![Mouse input on Nar Shaddaa](jk-input.png)
![Returning to the pillar on Nar Shaddaa](jk-return.png)
![Returning to the wall on Rebel Base](mots-return.png)

## Chrome

In local Chrome 158, the game canvas was 640 × 480 at 4× CSS scale. These are event-by-event captures from the canvas, retimed for comparison. The before build is web-mp 6dc096d9. Each fix was tested separately. The WASM was unchanged by the observer.

On stock JK1MP.GOB m2.jkl, four 1 px moves each way left −0.399484° on the base versus under 0.000001° with #215 at cad5faa6. Another 20 each way in the same run left −2.396901° versus under 0.000007°. The later #215 head changes a comment encoding and a test.

![Short reversal on the stock level](jkweb-short.png)
![Extended reversal on the stock level](jkweb-return.png)

The last section shows two stills from an m2.jkl test fixture with ordinary pointer lock. A synthetic initial jump, small movement, matching return and real turn correspond to +200, −0.25, −200 and −55 in game units. The final report became −255 on this baseline run and stayed −55 on #216 at 81682126. The raw lock runs also showed −255 and −55. In earlier runs timing could instead drop the last report. The center marks are overlays. These are local results, independent of the live JKWeb server.

![Pointer-lock overshoot](jkweb-lock.png)

The CSV contains the observed angles, inputs, source revisions and original screenshot hashes. Each Windows row uses the last camera sample of that update. Browser rows with no PNG are event samples inside the pointer-lock burst.
