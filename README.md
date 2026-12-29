# 2x2-Cube-Solver
A small Flipper Zero application to generate a solution to solve a 2x2x2 cube

## Usage
Input the sticker colors of each face. Since there is no centers on a 2x2, keep track of which face you choose to be the front and top. Once that is done for all six sides, click the solve button and follow the notation moves to solve the cube. Do the solution with the same orientation as the input, with the same face facing you and on the top that you started with. Once the solution is displayed, short press the back button to go back and re-input faces or long press to exit the app.

## Notation Overview
Each letter represents a face of the cube.
- F (Front)
- R (Right)
- B (Back)
- L (Left)
- U (Up)
- D (Down)

A standalone letter means turn that face 90 degrees clockwise, a letter followed by a ' symbol means 90 degrees counter-clockwise, and a letter followed by a 2 means a 180 degree turn. The turns are done relative to looking straight on the face, not from your current perspective.

More details and an interactive move viewer can be found <a target="_blank" href="https://cubingcompass.com/en/notation/2x2x2">here</a>.
