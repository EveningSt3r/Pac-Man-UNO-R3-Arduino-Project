#include <avr/io.h>
#include <avr/interrupt.h>
#include <stdlib.h>
#include <util/delay.h>
#include "timerISR.h"
#include "helper.h"
#include "periph.h"
#include "new_LCD.h"    // DATA_BUS / DATA_DDR changed to PORTC / DDRC
#include "spiAVR.h"
#include <avr/pgmspace.h>

/*
Name: Samuel You
E-Mail: syou029@ucr.edu
Discussion Section: 021
Custom Lab Week 9
https://www.youtube.com/shorts/YybMGoQLAZw

I acknowledge all content contained herein, excluding template or example code, is my own original work.
*/

#define NUM_TASKS 6
#define GCD_PERIOD 50
#define MAZE_W 16
#define MAZE_H 20

#define WALL_COLOR   0x001F   // blue
#define PELLET_COLOR 0xFFFF   // white
#define PAC_COLOR    0xFFE0   // yellow
#define GHOST_COLOR  0xF800   // red
#define BLACK 0x0000 // black

#define DIR_NONE 0
#define DIR_UP 1
#define DIR_DOWN 2
#define DIR_LEFT 3
#define DIR_RIGHT 4

// #define ghostX 7
// #define ghostY 8

#define RGB565(r,g,b) ((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

// pb0,1,2,3,5 in that order 
#define TFT_RST  0   
#define TFT_A0   1   
#define TFT_CS   2   
#define SPI_MOSI 3   
#define SPI_SCK  5 

#define SWRESET 0x01
#define SLPOUT  0x11
#define COLMOD  0x3A
#define DISPON  0x29
#define CASET   0x2A
#define RASET   0x2B
#define RAMWR   0x2C
#define MADCTL  0x36

#define TFT_W 128
#define TFT_H 160

#define PLAYING 0
#define WON 1
#define LOST 2

#define NOSOUND 0
#define EATSOUND 1
#define WINSOUND 2
#define LOSESOUND 3

#define NOTEEND 0
#define HIGHNOTE 0x03
#define MIDNOTE 0x04
#define LOWNOTE 0x05


typedef struct _task
{
    signed char state;         // Task's current state
    unsigned long period;      // Task period
    unsigned long elapsedTime; // Time elapsed since last task tick
    int (*TickFct)(int);       // Task tick function
} task;

task tasks[NUM_TASKS]; // declared task array with 5 tasks

const unsigned long joyPeriod = 50;
const unsigned long pacMovePeriod  = 200;
const unsigned long lcdPeriod = 100;
const unsigned long ghostPeriod = 400;
const unsigned long resetPeriod = 50;
const unsigned long buzzerPeriod = 50;

// gcd = 50

unsigned char projectDir = DIR_NONE; // projected direction (doesn't change until new input)
unsigned char pacDir = DIR_NONE, ghostDir = DIR_NONE; 
unsigned char pacX = 7;
unsigned char pacY = 16; // starting tile

unsigned char gameState = PLAYING;
unsigned char ghostX = 7;
unsigned char ghostY = 8;
unsigned char soundPlayed = NOSOUND;

const unsigned char eatsound[] = {MIDNOTE, NOTEEND};
const unsigned char winsound[] = {LOWNOTE, LOWNOTE, MIDNOTE, MIDNOTE, HIGHNOTE, HIGHNOTE, HIGHNOTE, HIGHNOTE, NOTEEND};
const unsigned char losesound[] = {HIGHNOTE, HIGHNOTE, MIDNOTE, MIDNOTE, LOWNOTE, LOWNOTE, LOWNOTE, LOWNOTE, NOTEEND};


unsigned int score = 0;
unsigned int pelletsLeft = 0;
unsigned int eaten[MAZE_H]; // bit x of eaten[y] is tile (x,y) and eaten == 1

void TimerISR() {
  for (unsigned int i = 0; i < NUM_TASKS; i++)
    { // Iterate through each task in the task array
        if (tasks[i].elapsedTime == tasks[i].period)
        {                                                      // Check if the task is ready to tick
            tasks[i].state = tasks[i].TickFct(tasks[i].state); // Tick and set the next state for this task
            tasks[i].elapsedTime = 0;                          // Reset the elapsed time for the next tick
        }
        tasks[i].elapsedTime += GCD_PERIOD; // Increment the elapsed time by GCD_PERIOD
    }
}


void HardwareReset() {
  PORTB &= ~(1 << TFT_RST);
  _delay_ms(200); // Pull RESET Low 
  PORTB |= (1 << TFT_RST);
  _delay_ms(200); // RESET high
}

void Send_Command(unsigned char cmd) {
  PORTB &= ~(1 << TFT_A0); // A0 = 0, this byte is a command
  PORTB &= ~(1 << TFT_CS); // select chip
  SPI_SEND(cmd); 
  PORTB |= (1 << TFT_CS); // deselect CS

}

void Send_Data(unsigned char data) {
  PORTB |= (1 << TFT_A0); // A0 = 1, this byte is data
  PORTB &= ~(1 << TFT_CS);
  SPI_SEND(data); 
  PORTB |= (1 << TFT_CS); // deselect
}

void ST7735_init() {
  HardwareReset(); // reset
  Send_Command(SWRESET); // all register default
  _delay_ms(150);
  Send_Command(SLPOUT); // wake up if sleep
  _delay_ms(200);
  Send_Command(COLMOD); // set format to 16-bit
  Send_Data(0x05);            // 16-bit color (RGB565): 2 bytes per pixel
  _delay_ms(10);
  Send_Command(DISPON); // display on
  _delay_ms(200);
}


void SetWindow(unsigned char x0, unsigned char y0, unsigned char x1, unsigned char y1) {
  Send_Command(CASET);
  // set x columns x0 to x1 and do the same for y (RASET)
  Send_Data(0x00);
  Send_Data(x0);

  Send_Data(0x00);
  Send_Data(x1);

  Send_Command(RASET);
  Send_Data(0x00);
  Send_Data(y0);
  Send_Data(0x00);
  Send_Data(y1);

}


// fill a tile
void fillRect(unsigned char x0, unsigned char y0, unsigned char x1, unsigned char y1, unsigned int color) {
  unsigned int count = (unsigned int)(x1 - x0 + 1) * (y1 - y0 + 1);
  unsigned char hi = color >> 8;
  unsigned char lo = color & 0xFF;

  SetWindow(x0,y0,x1,y1);
  Send_Command(RAMWR);

  PORTB |= (1 << TFT_A0);
  PORTB &= ~(1 << TFT_CS); // data mode

  for (unsigned int n = 0; n < count; n++) {
    SPI_SEND(hi);
    SPI_SEND(lo);
  }
  PORTB |=  (1 << TFT_CS);
}

const char maze [MAZE_H][MAZE_W + 1] PROGMEM = {
  // # = wall . = pellet o = power space = empty
  // wall = blue pellet = white pac = yellow ghost = red
  "################",
  "#......##......#",
  "#o##.#.##.#.##o#",
  "#..............#",
  "#.##.######.##.#",
  "#....#.##.#....#",
  "####.#....#.####",
  "####.#.##.#.####",
  "#....#.  .#....#",   // the two spaces are the ghost's start area
  "####.#.##.#.####",
  "#..............#",
  "#.##.######.##.#",
  "#o.#........#.o#",
  "##.#.#.##.#.#.##",
  "#....#.##.#....#",
  "#.####.##.####.#",
  "#..............#",
  "#.##.#.##.#.##.#",
  "#......##......#",
  "################"
};




void drawTile(unsigned char tx, unsigned char ty, char t) {
  unsigned char x = tx * 8;
  unsigned char y = ty * 8;

  if(t == '#') {
    fillRect(x,y,x + 7, y + 7, WALL_COLOR);
  } else {
    fillRect(x,y,x+7,y+7, BLACK); // if not wall game area
    if(t == '.') { // game area element
      fillRect(x+3,y+3,x+4,y+4, PELLET_COLOR);
    } else if (t == 'o') {
      fillRect(x+2, y+2, x+5, y+5, PELLET_COLOR);
    }

  }
}

void drawMaze() {
  for(unsigned char ty = 0; ty < MAZE_H; ty++) {
    for(unsigned char tx = 0; tx < MAZE_W; tx++) {
        char t = pgm_read_byte(&maze[ty][tx]);
        drawTile(tx, ty, t);
    }
  }
}

void drawSprite(unsigned char tx, unsigned char ty, unsigned int color) {
  unsigned char x = tx * 8;
  unsigned char y = ty * 8;
  fillRect(x,y,x+7,y+7, BLACK);
  // clear tile
  fillRect(x+2, y+1, x+5, y+6, color);
  fillRect(x+1, y+2, x+6, y+5, color);
}


unsigned char readResetButton() {
  return !((PIND >> 4) & 1);
}

unsigned char opposite(unsigned char dir) {
  if (dir == DIR_UP)    { return DIR_DOWN; }
  if (dir == DIR_DOWN)  { return DIR_UP; }
  if (dir == DIR_LEFT)  { return DIR_RIGHT; }
  if (dir == DIR_RIGHT) { return DIR_LEFT; }
  return DIR_NONE;
}

unsigned char absDiff(unsigned char a, unsigned char b) {
  return (a > b) ? (a - b) : (b - a);
}

char tileAt(unsigned char x, unsigned char y) {
  char t = pgm_read_byte(&maze[y][x]);
  if(t != '#' && ((eaten[y] >> x) & 1 )) { // if not a wall AND eaten then empty
    return ' ';
  }
  return t; // return original  
}

void stepPos(unsigned char dir, unsigned char* x, unsigned char* y) {
  if (dir == DIR_UP)    { (*y)--; }
  if (dir == DIR_DOWN)  { (*y)++; }
  if (dir == DIR_LEFT)  { (*x)--; }
  if (dir == DIR_RIGHT) { (*x)++; }
}

unsigned char canMove(unsigned char x, unsigned char y, unsigned char dir) {
  if(dir == DIR_NONE) {
    return 0;
  }
  stepPos(dir, &x, &y);
  if (x >= MAZE_W || y >= MAZE_H) {
    return 0;   // off the map
  }   
  if (pgm_read_byte(&maze[y][x]) == '#') {
    return 0;                         // wall
  }
  // if (x == ghostX && y == ghostY) {
  //   return 0;
  // }

  return 1;
}

void resetGame() {
  for(unsigned char y = 0; y < MAZE_H; y++) {
    eaten[y] = 0;
  }
  score = 0;
  pacX = 7;
  pacY = 16;
  ghostX = 7;
  ghostY = 8;
  projectDir = DIR_NONE;
  pacDir = DIR_NONE;
  ghostDir = DIR_NONE;
  soundPlayed = NOSOUND;
  gameState = PLAYING;

  eaten[pacY] |= (1U << pacX);
  pelletsLeft = 0;

  for(unsigned char y = 0; y < MAZE_H; y++) {
    for(unsigned char x = 0; x < MAZE_W; x++) {
      char t = tileAt(x,y);
      if(t == '.'|| t == 'o') {
        pelletsLeft++;
      }
    }
  }

  drawMaze();
  drawSprite(pacX, pacY, PAC_COLOR);
  drawSprite(ghostX, ghostY, GHOST_COLOR);

  lcd_clear();
  lcd_goto_xy(0, 0);
  lcd_write_str((char*)"Score: 0");
}


enum joyStates {
  joyStart,
  joyRead
};

enum pacManStates {
  pacStart,
  pacMove
};

enum lcdStates {
  lcdStart,
  lcdRun
};

enum ghostStates {
  ghostStart,
  ghostMove
};

enum resetStates {
  resetStart,
  resetWait,
  Pressed
};

enum buzzerStates {
  buzzerStart,
  buzzerIdle,
  buzzerOn
};

int TickFct_Joy(int state) {
  switch(state) {
    case joyStart:
      state = joyRead;
      break;
    case joyRead:
      break;
    default:
      state =  joyStart;
      break;
  }

  switch(state) {
    case joyRead:
      int dx = (int)ADC_read(0) - 512;
      int dy = (int)ADC_read(1) - 512;
      int ax = (dx < 0) ? -dx : dx;
      int ay = (dy < 0) ? -dy : dy;
      if( (ax > 100) || (ay > 100)) {
        if(ax > ay) {
          projectDir = (dx < 0) ? DIR_UP : DIR_DOWN;
        }
        if(ay > ax) {
          projectDir = (dy < 0) ? DIR_RIGHT: DIR_LEFT;
        }
      }
      break;
    default:
      break;
  }
    return state;
}

int TickFct_Pac(int state) {

  switch(state) {
    case pacStart:
      state = pacMove;
      break;
    case pacMove:
      break;
    default:
      state = pacStart;
      break;
  }

  switch(state) {
    case pacMove:
      if(gameState != PLAYING) {
        break;
      }
      if(canMove(pacX, pacY, projectDir))  {
        pacDir = projectDir;
      }
      if(canMove(pacX, pacY, pacDir)) {
        drawTile(pacX, pacY, ' '); // erase current
        stepPos(pacDir, &pacX, &pacY);

        char t = tileAt(pacX, pacY); // new current pos
        if(t == '.' || t == 'o') {
          eaten[pacY] |= (1U << pacX);
          score += (t == '.') ? 10 : 50;
          pelletsLeft--;
          soundPlayed = EATSOUND;
        }
        drawSprite(pacX, pacY, PAC_COLOR);
      }

      if(pacX == ghostX && pacY == ghostY) {
        gameState = LOST;
        soundPlayed = LOSESOUND;

      } else if (pelletsLeft == 0) {
        gameState = WON;
        soundPlayed = WINSOUND;
      }

      break;
    default:
      break;
  }
  return state;
}

int TickFct_LCD(int state) {
  static unsigned int shown = 0xFFFF;
  static unsigned char shownState = PLAYING;
  switch(state) {
    case lcdStart:
      state = lcdRun;
      break;
    case lcdRun:
      break;
    default:
      state = lcdStart;
      break;
  }

  switch(state) {
    case lcdRun:
    if(score != shown) {


      char buf[6];
      utoa(score, buf, 10);
      lcd_goto_xy(0,7);
      lcd_write_str(buf);
      shown = score;
    }
    if(gameState != shownState) {
      lcd_goto_xy(1,0);
      if(gameState == WON) {
        lcd_write_str((char*)"You Win!");
      } else if (gameState == LOST){
        lcd_write_str((char*)"Game Over");
      }
      shownState = gameState;
    }
    break;
  default:
    break;
  }

  return state;
}


int TickFct_Ghost(int state) {  
  switch(state) {
    case ghostStart:
      state = ghostMove;
      break;
    case ghostMove:
      break;
    default:
      state = ghostStart;
      break;
  }
  switch(state) {
    case ghostMove: {
      if(gameState != PLAYING) {
        break;
      }
      // pick best direction
      unsigned char best = DIR_NONE;
      unsigned char bestDist = 0xFF;
      for(unsigned char d = DIR_UP; d <= DIR_RIGHT; d++) {
        if(d == opposite(ghostDir) || !canMove(ghostX, ghostY, d)) {
          continue;
        }
        // find dist for every turn and compare to bestdist to see whether or not to turn
        unsigned char nx = ghostX, ny = ghostY;
        stepPos(d, &nx, &ny);
        unsigned char dist = absDiff(nx, pacX) + absDiff(ny, pacY); 
        if(dist < bestDist) {
          bestDist = dist;
          best = d;
        }
      }
      if(best == DIR_NONE) {
        best = opposite(ghostDir);
      }

      // redraw

      if(canMove(ghostX, ghostY, best)) {
        drawTile(ghostX, ghostY, tileAt(ghostX, ghostY)); // redraw original (moves over)
        stepPos(best, &ghostX, &ghostY);
        ghostDir = best;
        drawSprite(ghostX, ghostY, GHOST_COLOR);
      }

      if(ghostX == pacX && ghostY == pacY) {
        gameState = LOST;
        soundPlayed = LOSESOUND;
      }
      break;
    }
    default:
      break;
  }
    return state;
}

int TickFct_Reset(int state) {
  switch(state) {
    case resetStart:
      state = resetWait;
      break;
    case resetWait:
      if(readResetButton()) {
        state = Pressed;
      }
      break;
    case Pressed:
      if(!readResetButton()) {
        resetGame();
        state = resetWait;
      }
      break;
    default:
      state = resetStart;
      break;
  }
  switch(state) {
    case resetWait:
    case Pressed:
    default:
      break;
  }
  return state;
}

int TickFct_Buzzer(int state) {
  static const unsigned char* sound = 0;
  static unsigned char i = 0;
  switch(state) {
    case buzzerStart:
      state = buzzerIdle;
      break;
    case buzzerIdle:
      if(soundPlayed != NOSOUND) {
        if(soundPlayed == EATSOUND) {
          sound = eatsound;
        } else if (soundPlayed == WINSOUND) {
          sound = winsound;
        } else if (soundPlayed == LOSESOUND) {
          sound = losesound;
        }
        soundPlayed = NOSOUND;
        i = 0;
        state = buzzerOn;
      }
      break;
    case buzzerOn:
      if(sound[i] == NOTEEND) {
        state = buzzerIdle;
      }
      break;
    default:
      state = buzzerStart;
      break;
  }
  switch(state) {
    case buzzerIdle:
      OCR0A = 255;
      // silent
      break;
    case buzzerOn:
      TCCR0B = (TCCR0B & 0xF8) | sound[i];
      OCR0A = 128;
      i++;
      break;
    default:
      break;

  }
  return state;
}

int main(void) {
  DDRB = 0x2F; // TFT: PB0 RST PB1 A0 PB2 CS PB3 MOSI PB5 SCK
  PORTB = 0x05; // RST high
  DDRC = 0x3C; // LCD
  PORTC = 0x00;
  DDRD = 0x4C; // LCD E/RS, buzzer out
  PORTD = 0x10;


  ADC_init();

  TCCR0A |= (1 << COM0A1);
  TCCR0A |= (1 << WGM01) | (1 << WGM00);
  TCCR0B = (TCCR0B & 0xF8) | 0x03; // prescale 64
  OCR0A = 255; 

  SPI_INIT();
  SPCR |= (1 << SPR0); // Slow tick rate to prevent glitches
  SPSR &= ~(1 << SPI2X);
  ST7735_init();

  lcd_init();
  lcd_send_command(LCD_CMD_DISPLAY_NO_CURSOR);
  resetGame();
  


  tasks[0].period = joyPeriod;
  tasks[0].state = joyStart;
  tasks[0].elapsedTime = joyPeriod;
  tasks[0].TickFct = &TickFct_Joy;


  tasks[1].period = pacMovePeriod;
  tasks[1].state = pacStart;
  tasks[1].elapsedTime = pacMovePeriod;
  tasks[1].TickFct = &TickFct_Pac;

  tasks[2].period = lcdPeriod;
  tasks[2].state = lcdStart;
  tasks[2].elapsedTime = lcdPeriod;
  tasks[2].TickFct = &TickFct_LCD;

  tasks[3].period = ghostPeriod;
  tasks[3].state = ghostStart;
  tasks[3].elapsedTime = ghostPeriod;
  tasks[3].TickFct = &TickFct_Ghost;

  tasks[4].period = resetPeriod;
  tasks[4].state = resetStart;
  tasks[4].elapsedTime = resetPeriod;
  tasks[4].TickFct = &TickFct_Reset;


  tasks[5].period = buzzerPeriod;
  tasks[5].state = buzzerStart;
  tasks[5].elapsedTime = buzzerPeriod;
  tasks[5].TickFct = &TickFct_Buzzer;



  TimerSet(GCD_PERIOD);
  TimerOn();

  while(1) {

  }
}