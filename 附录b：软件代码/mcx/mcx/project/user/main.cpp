#include "zf_model_process.h"
#if defined(__cplusplus)
extern "C"
{
#endif /* __cplusplus */ 
#include "zf_common_headfile.h"
#include "color_tracer.h"

#include "zf_driver_uart.h"

gpio_struct gpio_key_1 =  {GPIO4, 2u};	//按钮
uint8 recognition_enabled = 0;					//识别功能开关
uint8 zfimage_enabled = 0;							//猪飞助手图传开关
uint8 zfsend_enabled = 0;								//猪飞助手print开关
uint8 onecolordetect_enabled = 0;				//单色阈值检测开关，0关1红2蓝3白
uint8 camera_data_head[] = {0xAA, 0x02, 0x60, 0x08, (SCC8660_W & 0xFF), (SCC8660_W >> 8), (SCC8660_H & 0xFF), (SCC8660_H >> 8)};
uint16 scc8660_copy[SCC8660_W*SCC8660_H];	//图像数据传输

uint8 outlyingflag = 0;					//0有关1无关
//uint8 correctflag = 0;					//0关闭1开始对正
uint8 outflag = 0;							//0没出1出界
uint8 boxflag = 0;							//0没有效箱子1定位有效箱子

int area_percentage;

//用户串口回调UART5
void zf_user_uart_callback(uint8 c)
{
    const uint8 response1[7] = {0xFF, 0xAA, 0x01, 0x81, 0x80, 0x7F, 0x1F};
    switch(c)
		{
        case 0x01:      //0x01初始化默认1
            user_uart_write_buffer(response1, 7);
            recognition_enabled = 1;
						boxflag = 0;
            break;
        case 0x02:      //0x02恢复默认功能
            recognition_enabled = 1;
						boxflag = 0;
            break;
				case 0x04:      //0x04推箱前微调功能
            recognition_enabled = 2;
						break;
				case 0x06:      //0x06判断出界功能
            recognition_enabled = 3;
            break;
        case 0x5A:      //0x5A停止所有动作
            recognition_enabled = 0;
            break;
        default:
            break;
    }
}

//调试串口回调UART4
void zf_debug_uart_callback(uint8 c)
{
    const uint8 response1[7] = {0xFF, 0xAA, 0x01, 0x81, 0x80, 0x7F, 0x1F};
    switch(c)
		{
        case 0x01:      //0x01初始化默认1
            user_uart_write_buffer(response1, 7);
            recognition_enabled = 1;
						boxflag = 0;
            break;
        case 0x02:      //0x02恢复默认功能
            recognition_enabled = 1;
						boxflag = 0;
            break;
				case 0x04:      //0x04推箱前微调功能
            recognition_enabled = 2;
						break;
				case 0x06:      //0x06判断出界功能
            recognition_enabled = 3;
            break;
        case 0x5A:      //0x5A停止所有动作
            recognition_enabled = 0;
            break;
        default:
            break;
    }
}

//main
int main(void)
{
    zf_board_init();	//初始化时钟、调试串口
    user_uart_init();	//初始化用户串口
    system_delay_ms(300);

    zf_debug_printf("debug_uart_init_finish\r\n");
    zf_user_printf("user_uart_init_finish\r\n");

    gpio_init(gpio_key_1, GPI, 0, PULL_UP);	//初始化引脚
    ips200_init();													//初始化屏幕
    scc8660_init();													//初始化摄像头
    while (1)
    {      
        if(scc8660_finish)
        {
            scc8660_finish = 0;
            ips200_show_scc8660((uint16_t*)g_camera_buffer);//屏幕显示图像
						draw_bigpoint(160, 120, RGB565_BLACK);//中点
/**/				//对正摄像头使用（可以不注释）
						ips200_draw_line(160-67, 60, 160+67, 60, RGB565_BLUE);
						ips200_draw_line(160, 70, 160, 210, RGB565_BLUE);
						ips200_draw_line(160-67, 70, 160-67, 50, RGB565_BLUE);
						ips200_draw_line(160+67, 70, 160+67, 50, RGB565_BLUE);
						ips200_draw_line(160-105, 35, 160-100, 35, RGB565_BLUE);
						ips200_draw_line(160+105, 35, 160+100, 35, RGB565_BLUE);
						//颜色阈值调试
						if(onecolordetect_enabled==1) fullsceen_detection(&target_color_condi);
						else if(onecolordetect_enabled==2) fullsceen_detection(&target_blue_condi);
						else if(onecolordetect_enabled==3) fullsceen_detection(&target_white_condi);
						//调试串口发送数据到猪飞助手
						if(zfimage_enabled==1)
						{
							memcpy(scc8660_copy, (uint16*)g_camera_buffer, SCC8660_IMAGE_SIZE);
							debug_uart_write_buffer(camera_data_head, 8);
							debug_uart_write_buffer((uint8*)scc8660_copy, SCC8660_IMAGE_SIZE);
						}
            // 按键配置颜色阈值
            if(!gpio_get_level(gpio_key_1))set_color_target_condi((*((uint16*)g_camera_buffer + SCC8660_H/2 * SCC8660_W + SCC8660_W/2)), &target_color_condi);
						// 如果启用||寻找色块
            if (recognition_enabled && color_trace(&target_color_condi, &target_pos_out))
            {
                area_percentage = (target_pos_out.w * target_pos_out.h * 300) / (SCC8660_W * SCC8660_H);			//面积占比
							  int x_persentage = target_pos_out.x*0.5;																											//横坐标
                // 红箱子标记		中心点：白色指次目标，黄色指无效目标，绿色指主目标
 								draw_bigpoint(target_pos_out.x, target_pos_out.y, RGB565_GREEN);
								
						// 数据发送逻辑协议
                if (recognition_enabled==1)
								{
										outlyingflag = 0;
										if (boxflag==0)
										{
												outlyingflag = bluedetect(&target_pos_out);
												if (outlyingflag==0 && area_percentage > 3 && area_percentage <= 8)
												{
														uint8_t data1[7] = {0xFF, 0xAA, 0x02, (uint8_t)x_persentage, (uint8_t)target_pos_out.y, 0x7F, 0x1F};
														user_uart_write_buffer(data1, 7);
														if (zfsend_enabled==1) zf_debug_printf("FIND_BOX");
//														for(int i=5; i<15; i++) draw_bigpoint(i, 10, RGB565_YELLOW);
												}
												else if (outlyingflag==0 && area_percentage > 8)
												{
														uint8_t data1[7] = {0xFF, 0xAA, 0x02, (uint8_t)x_persentage, (uint8_t)target_pos_out.y, 0x7F, 0x1F};
														user_uart_write_buffer(data1, 7);
														boxflag=1;
												}
										}
										else if (boxflag==1)
										{
												uint8_t data2[7] = {0xFF, 0xAA, 0x03, (uint8_t)x_persentage, (uint8_t)target_pos_out.y, 0x7F, 0x1F};
												user_uart_write_buffer(data2, 7);
												if (zfsend_enabled==1) zf_debug_printf("LOCATE_BOX");
//												for(int i=5; i<15; i++) draw_bigpoint(i, 10, RGB565_PINK);
										}
                }
								else if (recognition_enabled==2)
								{
//										for(int i=5; i<15; i++) draw_bigpoint(i, 10, RGB565_BROWN);
										uint8_t data3[7] = {0xFF, 0xAA, 0x04, (uint8_t)x_persentage, (uint8_t)target_pos_out.y, 0x7F, 0x1F};
										user_uart_write_buffer(data3, 7);
										if (zfsend_enabled==1) zf_debug_printf("CORRECTING...");
								}
								else if (recognition_enabled==3)
								{
//										for(int i=5; i<15; i++) draw_bigpoint(i, 10, RGB565_GREEN);
										outflag = outdetect();
										if (outflag==1)
										{
												uint8_t data6[7] = {0xFF, 0xAA, 0x06, 0xff, 0xff, 0x7F, 0x1F};
												user_uart_write_buffer(data6, 7);
												if (zfsend_enabled==1) zf_debug_printf("BOX_out");
										}
								}
            }
						else if (recognition_enabled==3)	//重复情况3，防止未识别到红箱子时无法进行出界判断
						{
//								for(int i=5; i<15; i++) draw_bigpoint(i, 10, RGB565_GREEN);
								outflag = outdetect();
								if (outflag==1)
								{
										uint8_t data6[7] = {0xFF, 0xAA, 0x06, 0xff, 0xff, 0x7F, 0x1F};
										user_uart_write_buffer(data6, 7);
										zf_debug_printf("BOX_out");
								}
						}
						//system_delay_ms(200);//观察时降低帧数（平时注释）
        }
    }
}

#if defined(__cplusplus)
}
#endif /* __cplusplus */