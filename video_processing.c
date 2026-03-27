#include <stdio.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <time.h>
#include <string.h>
#include <errno.h>
#include <stdlib.h>

//FPGA physical base addresses
#define KEY_BASE              0xFF200050
#define VIDEO_IN_BASE         0xFF203060
#define FPGA_ONCHIP_BASE      0xC8000000
#define FPGA_CHAR_BASE        0xC9000000

#define PAGE_SIZE 4096UL
#define PAGE_MASK (~(PAGE_SIZE - 1))

//used for memory mapping
static void *map_span(int fd, off_t phys_addr, size_t span_bytes)
{
    off_t base = phys_addr & PAGE_MASK;
    off_t off  = phys_addr - base;

    size_t map_len =
        ((off + span_bytes + PAGE_SIZE - 1) / PAGE_SIZE) * PAGE_SIZE;

    void *v = mmap(NULL, map_len,
                   PROT_READ | PROT_WRITE,
                   MAP_SHARED, fd, base);

    if (v == MAP_FAILED)
        return NULL;

    return (uint8_t *)v + off;
}

static volatile uint32_t *map32(int fd, off_t phys_addr)
{
    return (volatile uint32_t *)map_span(fd, phys_addr, sizeof(uint32_t));
}

static volatile uint16_t *map16_span(int fd, off_t phys_addr, size_t span)
{
    return (volatile uint16_t *)map_span(fd, phys_addr, span);
}

static volatile uint8_t *map8_span(int fd, off_t phys_addr, size_t span)
{
    return (volatile uint8_t *)map_span(fd, phys_addr, span);
}

   
static uint16_t frame[240][320];   //using uint16_t here for 16 bit pixel value for RGB565
int screen_captures = 0;

void capture_frame(volatile uint16_t *Video_Mem_ptr)
{
    int x, y;
    screen_captures += 1;

    // capture
    for (y = 0; y < 240; y++) {
        for (x = 0; x < 320; x++) {
            frame[y][x] = Video_Mem_ptr[(y << 9) + x];
        }
    }
    // display back (test)
    //for (y = 0; y < 240; y++) {
        //for (x = 0; x < 320; x++) {
            //Video_Mem_ptr[(y << 9) + x] = frame[y][x];
        //}
    //}
}

//prints string proivuded in CHar_buf_ptr to screen overlay
void VGA_text(volatile uint8_t *Char_buf_ptr, int x, int y, const char *text)
{
    int i = 0;
    //bounds check
    if (x < 0 || x >= 80 || y < 0 || y >= 60)
        return;

    // writes chars until string ends or visible row limit is reached
    while (text[i] != '\0' && (x + i) < 80) {
        Char_buf_ptr[(y << 7) + x + i] = (uint8_t)text[i];   // stride = 128
        i++;
    }
}

void vertical_flip(volatile uint16_t *Video_Mem_ptr)
{
    int x, y;
    uint16_t temp;
   
    for (y = 0; y < 120; y++) {
        for (x = 0; x < 320; x++) {
            temp = frame[y][x];
            frame[y][x] = frame[239 - y][x];
            frame[239 - y][x] = temp;
        }
    }

    for (y = 0; y < 240; y++) {
        for (x = 0; x < 320; x++) {
            Video_Mem_ptr[(y << 9) + x] = frame[y][x];
        }
    }
}

void horizontal_flip(volatile uint16_t *Video_Mem_ptr)
{
    int x, y;
    uint16_t temp;

    for (y = 0; y < 240; y++) {
        for (x = 0; x < 160; x++) {
            temp = frame[y][x];
            frame[y][x] = frame[y][319 - x];
            frame[y][319 - x] = temp;
        }
    }

    for (y = 0; y < 240; y++) {
        for (x = 0; x < 320; x++) {
            Video_Mem_ptr[(y << 9) + x] = frame[y][x];
        }
    }
}

void threshold_blackwhite(volatile uint16_t *Video_Mem_ptr)
{
    int x, y;
    uint16_t pixel;
    int r, g, b;
    int gray;

    for (y = 0; y < 240; y++) {
        for (x = 0; x < 320; x++) {
            pixel = frame[y][x];

            r = (pixel >> 11) & 0x1F;
            g = (pixel >> 5)  & 0x3F;
            b = pixel & 0x1F;

            gray = (r * 299 + g * 587 + b * 114) / 1000;

            if (gray > 20)
                frame[y][x] = 0xFFFF;   // white
            else
                frame[y][x] = 0x0000;   // black
        }
    }

    for (y = 0; y < 240; y++) {
        for (x = 0; x < 320; x++) {
            Video_Mem_ptr[(y << 9) + x] = frame[y][x];
        }
    }
}

void threshold_whiteblack(volatile uint16_t *Video_Mem_ptr)
{
    int x, y;
    uint16_t pixel;
    int r, g, b;
    int gray;

    for (y = 0; y < 240; y++) {
        for (x = 0; x < 320; x++) {
            pixel = frame[y][x];

            r = (pixel >> 11) & 0x1F;
            g = (pixel >> 5)  & 0x3F;
            b = pixel & 0x1F;

            gray = (r * 299 + g * 587 + b * 114) / 1000;

            if (gray < 20)
                frame[y][x] = 0xFFFF;   // white
            else
                frame[y][x] = 0x0000;   // black
        }
    }

    for (y = 0; y < 240; y++) {
        for (x = 0; x < 320; x++) {
            Video_Mem_ptr[(y << 9) + x] = frame[y][x];
        }
    }
}

int main(void)
{

    int fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0) {
        perror("open(/dev/mem)");
        return 1;
    }

    //map hardware regions 

    volatile uint32_t *KEY_ptr =
        map32(fd, KEY_BASE);

    volatile uint32_t *VID_reg3 =
        map32(fd, VIDEO_IN_BASE + 0xC);

    volatile uint16_t *Video_Mem_ptr =
        map16_span(fd, FPGA_ONCHIP_BASE,
                   512 * 240 * 2);  // stride 512, 240 rows

    volatile uint8_t *Char_buf_ptr =
        map8_span(fd, FPGA_CHAR_BASE,
                  128 * 60);

    if (!KEY_ptr || !VID_reg3 ||
        !Video_Mem_ptr || !Char_buf_ptr) {
        perror("mmap failed");
        close(fd);
        return 1;
    }

    *VID_reg3 = 0x4; //enable vid stream

    int capture_count = 0;
    int krark = 0; //value of this var = which button is currently pressed

    while (1)
    {
        uint32_t key = *KEY_ptr;

        char buffer[50];

        sprintf(buffer, "Captures: %d", screen_captures);
        VGA_text(Char_buf_ptr, 0, 0, buffer);
 
        time_t curr_time;
        struct tm *time_info;

        setenv("TZ", "America/New_York", 1);
        tzset();

        time(&curr_time);
        time_info = localtime(&curr_time);

        sprintf(buffer, "%04d-%02d-%02d %02d:%02d:%02d",
        time_info->tm_year + 1900,
        time_info->tm_mon + 1,
        time_info->tm_mday,
        time_info->tm_hour,
        time_info->tm_min,
        time_info->tm_sec);
        //sprintf(buffer, "%s", ctime(&curr_time));
        VGA_text(Char_buf_ptr, 0, 4, buffer);

        if (key & 0x1)                         // KEY0 pressed
        {
            if (krark != 1) {
                krark = 1;
                *(VID_reg3) = 0x0;            // stop live video
                capture_frame(Video_Mem_ptr);     // hold captured image while pressed
            }
        }
        else if (key & 0x2)                   // KEY1 pressed
        {
            if (krark != 2) {
                krark = 2;
                *(VID_reg3) = 0x0;
                capture_frame(Video_Mem_ptr);
                vertical_flip(Video_Mem_ptr); // stop live video
            }
        }
        else if (key & 0x4)                   // KEY2 pressed
        {
            if (krark != 3) {
                krark = 3;
                *(VID_reg3) = 0x0;            // stop live video
                capture_frame(Video_Mem_ptr);
                horizontal_flip(Video_Mem_ptr);
            }
        }
        else if (key & 0x8)                   // KEY3 pressed
        {
            if (krark != 4) {
                krark = 4;
                *(VID_reg3) = 0x0;            // stop live video
                capture_frame(Video_Mem_ptr);
                threshold_blackwhite(Video_Mem_ptr);
                sleep(1);
                threshold_whiteblack(Video_Mem_ptr);
            }
        }
        else                                  // no key pressed
        {
            if (krark != 0) {
                krark = 0;
                *(VID_reg3) = 0x4;            // resume live video
            }
        }
    }
    return 0;
} 