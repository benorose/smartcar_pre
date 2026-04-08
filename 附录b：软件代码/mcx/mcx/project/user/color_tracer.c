#include "color_tracer.h"

#define min3v(v1, v2, v3)   ((v1)>(v2)? ((v2)>(v3)?(v3):(v2)):((v1)>(v3)?(v3):(v1)))
#define max3v(v1, v2, v3)   ((v1)<(v2)? ((v2)<(v3)?(v3):(v2)):((v1)<(v3)?(v3):(v1)))
#define SWAPBYTE(h) ((((uint16_t)h << 8)&0xFF00) | ((uint16_t)h >> 8))
//老校区实验室阈值
target_condi_struct target_color_condi = {236, 19, 40, 240, 20, 168, 20, 20, 300, 300};	//红色阈值
target_condi_struct target_white_condi = {0, 240, 0, 240, 85, 240, 1,1, 40, 40};				//白色阈值
target_condi_struct target_blue_condi = {122, 165, 50, 200, 0, 85, 1,1, 40, 40};				//蓝色阈值 与白色必须互斥
//调试赛道阈值
//target_condi_struct target_color_condi = {235, 23, 50, 240, 25, 160, 20, 20, 300, 300};	//红色阈值
//target_condi_struct target_white_condi = {0, 240, 0, 240, 75, 240, 1,1, 40, 40};				//白色阈值
//target_condi_struct target_blue_condi = {128 , 165 , 25, 200, 0, 75, 1,1, 40, 40};				//蓝色阈值 与白色必须互斥
//比赛场地阈值
//target_condi_struct target_color_condi = {236, 19, 60, 240, 25, 160, 20, 20, 300, 300};	//红色阈值
//target_condi_struct target_white_condi = {0, 240, 0, 240, 95, 240, 1,1, 40, 40};				//白色阈值
//target_condi_struct target_blue_condi = {120 , 168 , 10, 200, 0, 95, 1,1, 40, 40};				//蓝色阈值 与白色必须互斥

result_struct target_pos_out = {0};																											//输出结果
result_struct candidate[CANDIDATE_MAX] = {0};
static int candidate_count = 0;
float levelness =0.0;//水平度
float left_row, right_row;

int ycontinue, xcontinue=0;//记录已检测




//-----------------------------------------------------------------------------------------------数字转化RGB
static void readcolor(unsigned int x, unsigned int y, color_rgb_struct* rgb)
{
    unsigned short c16;
    c16 = SWAPBYTE(*((uint16*)g_camera_buffer + y * SCC8660_W + x));
    rgb->red   = (unsigned char)((c16 & 0xf800) >> 8);
    rgb->green = (unsigned char)((c16 & 0x07e0) >> 3);
    rgb->blue  = (unsigned char)((c16 & 0x001f) << 3);
}

//-----------------------------------------------------------------------------------------------RGB转化HSL
static void rgbtohsl(const color_rgb_struct* rgb, color_hsl_struct* hsl)
{
    int h, s, l, maxval, minval, difval;
    int r  = rgb->red;
    int g  = rgb->green;
    int b  = rgb->blue;

    maxval = max3v(r, g, b);
    minval = min3v(r, g, b);

    difval = maxval - minval;

    //计算亮度
    l = (maxval + minval) * 240 / 255 / 2;

    if(maxval == minval)
    {
        h = 0;
        s = 0;
    }
    else
    {
        //计算色调
        if(maxval == r)
        {
            if(g >= b)
            {
                h = 40 * (g - b) / (difval);
            }
            else
            {
                h = 40 * (g - b) / (difval) + 240;
            }
        }
        else if(maxval == g)
        {
            h = 40 * (b - r) / (difval) + 80;
        }
        else if(maxval == b)
        {
            h = 40 * (r - g) / (difval) + 160;
        }
        //计算饱和度
        if(l == 0)
        {
            s = 0;
        }
        else if(l <= 120)
        {
            s = (difval) * 240 / (maxval + minval);
        }
        else
        {
            s = (difval) * 240 / (480 - (maxval + minval));
        }
    }
    hsl->hue = (unsigned char)(((h > 240) ? 240 : ((h < 0) ? 0 : h)));
    hsl->saturation = (unsigned char)(((s > 240) ? 240 : ((s < 0) ? 0 : s)));
    hsl->luminance = (unsigned char)(((l > 240) ? 240 : ((l < 0) ? 0 : l)));
}

//-----------------------------------------------------------------------------------------------颜色匹配
static int colormatch(const color_hsl_struct* hsl, const target_condi_struct* condition)
{
    int hue_match = 0;
    if (condition->h_min > condition->h_max) {
        hue_match = (hsl->hue >= condition->h_min || hsl->hue <= condition->h_max);
    } else {
        hue_match = (hsl->hue >= condition->h_min && hsl->hue <= condition->h_max);
    }
    int sat_match = (hsl->saturation >= condition->s_min && hsl->saturation <= condition->s_max);
    int lum_match = (hsl->luminance >= condition->l_min && hsl->luminance <= condition->l_max);
    return hue_match && sat_match && lum_match;
}

//-----------------------------------------------------------------------------------------------判断有效中心
static int centredetect(unsigned int x, unsigned int y, int safety_margin)
{
    for (int i = 0; i < candidate_count; i++)
		{
        result_struct* region = &candidate[i];
        if (x >= (region->x - region->w*0.5 - safety_margin) && 
            x <= (region->x + region->w*0.5 + safety_margin) &&
            y >= (region->y - region->h*0.5 - safety_margin) && 
            y <= (region->y + region->h*0.5 + safety_margin)) 
				{
            return 1;  // 在已检测区域内
        }
    }
    return 0;  // 不在任何已检测区域内
}

//-----------------------------------------------------------------------------------------------寻找中心点
static int searchcentre(unsigned int* x, unsigned int* y, const target_condi_struct* condition, const search_area_struct* area)
{
    unsigned int spacex, spacey, i, j, k, failcount = 0;
    color_rgb_struct rgb;
    color_hsl_struct hsl;

    spacex = condition->width_min / 3;
    spacey = condition->hight_min / 3;
		if(area->y_start + ycontinue + spacey > area->y_end && area->x_start + xcontinue + spacex > area->x_end)
		{
				xcontinue=0;
				ycontinue=0;
				return 0;
		}
		int safety_margin = MAX(condition->width_min*0.35, condition->hight_min*0.35);
    for(i = area->y_start + ycontinue; i < area->y_end; i += spacey)
    {
        for(j = area->x_start + xcontinue; j < area->x_end; j += spacex)
        {
						// 不要在已经找到的色块处重复寻找中心点
						if (centredetect(j, i, safety_margin)) continue;
						// 颜色匹配
            failcount = 0;
            for(k = 0; k < spacex + spacey; k++)
            {
                if(k < spacex)
                {
                    readcolor(j + k, i + spacey / 2, &rgb);
                }
                else
                {
                    readcolor(j + spacex / 2, i + (k - spacex), &rgb);
                }
                rgbtohsl(&rgb, &hsl);

                if(!colormatch(&hsl, condition))
                {
                    failcount++;
                }
                if(failcount > ((spacex + spacey) >> ALLOW_FAIL_PER))
                {
                    break;
                }
            }
            if(k == spacex + spacey)
            {
                *x = j + spacex / 2;
                *y = i + spacey / 2;
								ycontinue = i-area->y_start;
								xcontinue = j-area->x_start;
                return 1;
            }
        }
    }
		xcontinue=0;
		ycontinue=0;
    return 0;
}

//-----------------------------------------------------------------------------------------------寻找腐蚀边界
static int corrode(unsigned int oldx, unsigned int oldy, const target_condi_struct* condition, result_struct* resu)
{
    unsigned int xmin, xmax, ymin, ymax, i, failcount = 0;
    color_rgb_struct rgb;
    color_hsl_struct hsl;

    for(i = oldx; i > IMG_X; i--)
    {
        readcolor(i, oldy, &rgb);
        rgbtohsl(&rgb, &hsl);
        if(!colormatch(&hsl, condition))
        {
            failcount++;
        }
        if(failcount > (((condition->width_min + condition->width_max) >> 2) >> ALLOW_FAIL_PER))
        {
            break;
        }
    }
    xmin = i;
    failcount = 0;

    for(i = oldx; i < IMG_X + IMG_W; i++)
    {
        readcolor(i, oldy, &rgb);
        rgbtohsl(&rgb, &hsl);
        if(!colormatch(&hsl, condition))
        {
            failcount++;
        }
        if(failcount > (((condition->width_min + condition->width_max) >> 2) >> ALLOW_FAIL_PER))
        {
            break;
        }
    }
    xmax = i;
    failcount = 0;

    for(i = oldy; i > IMG_Y; i--)
    {
        readcolor(oldx, i, &rgb);
        rgbtohsl(&rgb, &hsl);
        if(!colormatch(&hsl, condition))
        {
            failcount++;
        }
        if(failcount > (((condition->hight_min + condition->hight_max) >> 2) >> ALLOW_FAIL_PER))
        {
            break;
        }
    }
    ymin = i;
    failcount = 0;

    for(i = oldy; i < IMG_Y + IMG_H; i++)
    {
        readcolor(oldx, i, &rgb);
        rgbtohsl(&rgb, &hsl);
        if(!colormatch(&hsl, condition))
        {
            failcount++;
        }
        if(failcount > (((condition->hight_min + condition->hight_max) >> 2) >> ALLOW_FAIL_PER))
        {
            break;
        }
    }
    ymax = i;
    failcount = 0;

    resu->x = (xmin + xmax) / 2;
    resu->y = (ymin + ymax) / 2;
    resu->w = xmax - xmin;
    resu->h = ymax - ymin;
		
		// 形状验证
    float aspect_ratio = (float)resu->w / (float)resu->h;
    float expected_ratio = (float)condition->width_min / (float)condition->hight_min;
    bool valid_shape = (aspect_ratio > expected_ratio * 0.5) && (aspect_ratio < expected_ratio * 2);
    // 尺寸验证
    bool valid_size = ((resu->w > condition->width_min) && (resu->h > condition->hight_min) &&
                      (resu->w < condition->width_max) && (resu->h < condition->hight_max));
    return valid_size && valid_shape;
}

//-----------------------------------------------------------------------------------------------红色下方区域
static void getbluearea(const result_struct* red_result, search_area_struct* area_below)
{
    area_below->x_start = red_result->x - (red_result->w*0.4);
    area_below->x_end = red_result->x + (red_result->w*0.4);
    area_below->y_start = red_result->y - (red_result->h*0.5);
    area_below->y_end = red_result->y - (red_result->h*0.5) - (red_result->h*0.25);

    if (area_below->y_end < IMG_Y) area_below->y_end = IMG_Y;
}

//-----------------------------------------------------------------------------------------------确认蓝色特征
int bluedetect(const result_struct* red_result)
{
    search_area_struct area_below;
    getbluearea(red_result, &area_below);  
    const unsigned int sample_step = 4;         
    const unsigned int min_blue_pixels = 5;      
    const unsigned int max_samples = 1000;        
    
    unsigned int x, y, blue_count = 0, sample_count = 0;
    color_rgb_struct rgb;
    color_hsl_struct hsl;

    for (y = area_below.y_start; y > area_below.y_end && sample_count < max_samples; y -= sample_step)
		{
        for (x = area_below.x_start; x < area_below.x_end && sample_count < max_samples; x += sample_step)
				{
            readcolor(x, y, &rgb);   
            rgbtohsl(&rgb, &hsl);    
            if (colormatch(&hsl, &target_blue_condi)) 
						{
								blue_count++;  
								draw_bigpoint(x, y, RGB565_PINK);
						}       
            sample_count++;
            if (blue_count >= min_blue_pixels) return 1;
        }
    }
		
    return 0;
}

//-----------------------------------------------------------------------------------------------水平矫正检测
int levelnessdetect(const result_struct* red_result)
{
    int ystart = 60, yend = 205;
		int lxend, rxend;
    int left_count = 0, right_count = 0;
    left_row = 0.0, right_row = 0.0;				// 水平值初始化
    struct {																// 交变点存储结构体
        float y;
        int x;
        int y_coord;
        bool valid;
    } left_points[100], right_points[100];  
    int col_offset = red_result->w/10; 			// 扫描偏移量		
    int left_col, right_col;
    // 计算扫描起始列
    left_col = red_result->x - red_result->w/2 - col_offset;
    right_col = red_result->x + red_result->w/2 + col_offset;
		
		color_rgb_struct rgb;
    color_hsl_struct hsl;
		int prev_blue = 0, curr_blue;
    int prev_white = 0, curr_white;
    // 扫描赛道交变点
			// 左
    int left_scan_cols = 0;
    for (int x = left_col; left_scan_cols < red_result->w*CW && x > IMG_X; x--)
    {
        prev_blue = 0;
        prev_white = 0;
        bool has_red = false;
        for (int y = ystart; y < yend; y++)
        {
            readcolor(x, y+2, &rgb);
            rgbtohsl(&rgb, &hsl);
            // 先检测红色像素
            if (colormatch(&hsl, &target_color_condi)) 
						{
                has_red = true;
                break;  // 发现红色像素，跳出当前列的检测
            }
            // 再检测蓝白交变点
						readcolor(x, y, &rgb);
						rgbtohsl(&rgb, &hsl);
            curr_blue = !colormatch(&hsl, &target_white_condi);
            curr_white = !curr_blue;
            if ((prev_blue && curr_white) || (prev_white && curr_blue)) 
            {
                if (left_count < 100) 
								{
                    left_points[left_count].y = y;
                    left_points[left_count].x = x;
                    left_points[left_count].y_coord = y;
                    left_points[left_count].valid = false;
                    left_count++;
                }
                break;
            }
            prev_blue = curr_blue;
            prev_white = curr_white;
        }
        // 扫到红箱子不算
        if (!has_red) {
            left_scan_cols++;
						if (left_scan_cols >= red_result->w*CW || x == IMG_X) lxend = x;
        }
    }
			// 右
    int right_scan_cols = 0;
    for (int x = right_col; right_scan_cols < red_result->w*CW && x < IMG_X + IMG_W; x++)
    {
        prev_blue = 0;
        prev_white = 0;
        bool has_red = false;
        
        for (int y = ystart; y < yend; y++)
        {
            readcolor(x, y+2, &rgb);
            rgbtohsl(&rgb, &hsl);
            // 先检测红色像素
            if (colormatch(&hsl, &target_color_condi))
						{
                has_red = true;
                break;  // 发现红色像素，跳出当前列的检测
            }
            // 再检测蓝白交变点
						readcolor(x, y, &rgb);
						rgbtohsl(&rgb, &hsl);
            curr_blue = !colormatch(&hsl, &target_white_condi);
            curr_white = !curr_blue;
            if ((prev_blue && curr_white) || (prev_white && curr_blue)) 
            {
                if (right_count < 100) {
                    right_points[right_count].y = y;
                    right_points[right_count].x = x;
                    right_points[right_count].y_coord = y;
                    right_points[right_count].valid = false;
                    right_count++;
                }
                break;
            }
            prev_blue = curr_blue;
            prev_white = curr_white;
        }
        // 扫到红箱子不算
        if (!has_red) {
            right_scan_cols++;
						if (right_scan_cols >= red_result->w*CW || x == IMG_X + IMG_W) rxend = x;
        }
    }
    
    // 四分法筛选有效点
			// 左
    if (left_count > red_result->w*CW*0.3) {
        float y_values[100];
        for (int i = 0; i < left_count; i++) {
            y_values[i] = left_points[i].y;
        }
        for (int i = 0; i < left_count - 1; i++) {
            for (int j = i + 1; j < left_count; j++) {
                if (y_values[i] > y_values[j]) {
                    float temp = y_values[i];
                    y_values[i] = y_values[j];
                    y_values[j] = temp;
                }
            }
        }
        int q1_idx = left_count / 4;
        int q3_idx = left_count * 3 / 4;
        float q1 = y_values[q1_idx];
        float q3 = y_values[q3_idx];
        float iqr = q3 - q1;
        float lower_bound = q1 - 1.5 * iqr;
        float upper_bound = q3 + 1.5 * iqr;
        float valid_sum = 0;
        int valid_count = 0;
        for (int i = 0; i < left_count; i++) {
            if (left_points[i].y >= lower_bound && left_points[i].y <= upper_bound) {
                left_points[i].valid = true;
                valid_sum += left_points[i].y;
                valid_count++;
            }
        }
        //避免有效点太少
        if (valid_count > red_result->w*CW*0.5) {
            left_row = valid_sum / valid_count;
        }
    }
			// 右
    if (right_count > red_result->w*CW*0.3) {
        float y_values[100];
        for (int i = 0; i < right_count; i++) {
            y_values[i] = right_points[i].y;
        }
        for (int i = 0; i < right_count - 1; i++) {
            for (int j = i + 1; j < right_count; j++) {
                if (y_values[i] > y_values[j]) {
                    float temp = y_values[i];
                    y_values[i] = y_values[j];
                    y_values[j] = temp;
                }
            }
        }
        int q1_idx = right_count / 4;
        int q3_idx = right_count * 3 / 4;
        float q1 = y_values[q1_idx];
        float q3 = y_values[q3_idx];
        float iqr = q3 - q1;
        float lower_bound = q1 - 1.5 * iqr;
        float upper_bound = q3 + 1.5 * iqr;
        float valid_sum = 0;
        int valid_count = 0;
        for (int i = 0; i < right_count; i++) {
            if (right_points[i].y >= lower_bound && right_points[i].y <= upper_bound) {
                right_points[i].valid = true;
                valid_sum += right_points[i].y;
                valid_count++;
            }
        }
        //避免有效点太少
        if (valid_count > red_result->w*CW*0.5) {
            right_row = valid_sum / valid_count;
        }
    }
    
/* // 画检测范围（平时注释，不然会掉帧）
    ips200_draw_line(left_col, ystart, lxend, ystart, RGB565_YELLOW);
    ips200_draw_line(left_col, yend, lxend, yend, RGB565_YELLOW);
    ips200_draw_line(left_col, ystart, left_col, yend, RGB565_YELLOW);
    ips200_draw_line(lxend, ystart, lxend, yend, RGB565_YELLOW);
    
    ips200_draw_line(rxend, ystart, rxend, yend, RGB565_YELLOW);
    ips200_draw_line(right_col, ystart, right_col, yend, RGB565_YELLOW);
    ips200_draw_line(right_col, yend, rxend, yend, RGB565_YELLOW);
    ips200_draw_line(right_col, ystart, rxend, ystart, RGB565_YELLOW);  
    // 绘点（平时注释，不然会掉帧）
    for (int i = 0; i < left_count; i++) {
        draw_bigpoint(left_points[i].x, left_points[i].y_coord, 
                     left_points[i].valid ? RGB565_GREEN : RGB565_PINK);
    }
    for (int i = 0; i < right_count; i++) {
        draw_bigpoint(right_points[i].x, right_points[i].y_coord, 
                     right_points[i].valid ? RGB565_GREEN : RGB565_PINK);
    }
*/   
    // 判断左右行水平度
    levelness = abs(left_row - right_row);
    if (left_row != 0 && right_row != 0 && (levelness < 4)) return 2;
    return 1;
}
//-----------------------------------------------------------------------------------------------推箱出界判断
int outdetect(void)
{
		int xoffset = 100, yset = 35;
	  int non_white_count = 0;
    color_rgb_struct rgb;
    color_hsl_struct hsl;
	
    for (int x = 160-xoffset-5; x <= 160-xoffset; x++)
		{
        for (int y = yset-1; y <= yset+1; y++) 
				{
            readcolor(x, y, &rgb);
            rgbtohsl(&rgb, &hsl);
						ips200_draw_point(x, y, RGB565_PURPLE);
            if (colormatch(&hsl, &target_blue_condi))
						{
								non_white_count++;
								ips200_draw_point(x, y, RGB565_PINK);
						}
						
        }
    }
    for (int x = 160+xoffset; x <= 160+xoffset+5; x++)
		{
        for (int y = yset-1; y <= yset+1; y++)
			{
            readcolor(x, y, &rgb);
            rgbtohsl(&rgb, &hsl);
						ips200_draw_point(x, y, RGB565_PURPLE);
            if (colormatch(&hsl, &target_blue_condi))
						{
								non_white_count++;
								ips200_draw_point(x, y, RGB565_PINK);
						}
        }
    }
    if (non_white_count > 13)	return 1;	// 超过阈值认为出界
    return 0;
}

//-----------------------------------------------------------------------------------------------全屏检测
void fullsceen_detection(const target_condi_struct* condition)
{
    int non_blue_count = 0;
		color_rgb_struct rgb;
    color_hsl_struct hsl;
    for (int x = 0; x < SCC8660_W; x++)
		{
        for (int y = 0; y < SCC8660_H; y++)
				{
            readcolor(x, y, &rgb);
            rgbtohsl(&rgb, &hsl);
            ips200_draw_point(x, y, RGB565_BLUE);
						//此处改要测的目标阈值
            if (!colormatch(&hsl, condition)) ips200_draw_point(x, y, RGB565_YELLOW);
        }
    }
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介     通过rgb565的数据设置色块识别的颜色范围
// 参数说明     rgb565_data                     rgb565数据，这里可以直接传入摄像头数据
// 参数说明     condition                       色块颜色的阈值结构体
// 使用示例     set_color_target_condi(scc8660_image[60][80], &target_color_condi);
//-------------------------------------------------------------------------------------------------------------------
void set_color_target_condi(uint16 rgb565_data, target_condi_struct* condition)
{
    color_rgb_struct rgb;
    color_hsl_struct hsl;
    rgb.red   = (unsigned char)((SWAPBYTE(rgb565_data) & 0xf800) >> 8);
    rgb.green = (unsigned char)((SWAPBYTE(rgb565_data) & 0x07e0) >> 3);
    rgb.blue  = (unsigned char)((SWAPBYTE(rgb565_data) & 0x001f) << 3);

    rgbtohsl(&rgb, &hsl);


    if(hsl.hue > CONDI_H_RANGE)
    {
        condition->h_min = hsl.hue - CONDI_H_RANGE;
    }
    else
    {
        condition->h_min = 0;
    }
    if(hsl.hue < (240 - CONDI_H_RANGE))
    {
        condition->h_max = hsl.hue + CONDI_H_RANGE;
    }
    else
    {
        condition->h_max = 240;
    }

    if(hsl.saturation > CONDI_S_RANGE)
    {
        condition->s_min = hsl.saturation - CONDI_S_RANGE;
    }
    else
    {
        condition->s_min = 0;
    }
    if(hsl.saturation < (240 - CONDI_S_RANGE))
    {
        condition->s_max = hsl.saturation + CONDI_S_RANGE;
    }
    else
    {
        condition->s_max = 240;
    }


    if(hsl.luminance > CONDI_L_RANGE)
    {
        condition->l_min = hsl.luminance - CONDI_L_RANGE;
    }
    else
    {
        condition->l_min = 0;
    }
    if(hsl.luminance < (240 - CONDI_L_RANGE))
    {
        condition->l_max = hsl.luminance + CONDI_L_RANGE;
    }
    else
    {
        condition->l_max = 240;
    }

}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介     色块识别
// 参数说明     target_condi_struct             色块颜色的阈值结构体
// 参数说明     resu                            目标的位置输出结构体
// 返回参数     int                             输出1表示识别到目标，否则输出0
// 使用示例     color_trace(&target_color_condi, &target_pos_out)
//-------------------------------------------------------------------------------------------------------------------
int color_trace(const target_condi_struct* condition, result_struct* resu)
{
    search_area_struct area = {IMG_X, IMG_X + IMG_W, IMG_Y, IMG_Y + IMG_H};
    result_struct result;
		unsigned int x0 = 0, y0 = 0;
		memset(candidate, 0, sizeof(candidate)); 
		candidate_count = 0;
		int err_count = 0;
		int best_idx = 0;    
		
		while (candidate_count < 3)
		{
        // 寻找中心点
        if (searchcentre(&x0, &y0, condition, &area)) draw_bigpoint(x0, y0, RGB565_GREEN);
				else break;  // 没有更多中心点可检测
        // 迭代腐蚀边界
        result.x = x0;
        result.y = y0;
        for (int i = 0; i < ITERATE_NUM; i++) corrode(result.x, result.y, condition, &result);
        
        // 保存目标
        candidate[candidate_count++] = result;
    }
		
		//最优目标挑选 
    if (candidate_count == 0) return 0;	//没找到 退出
		else
		{
        unsigned int max_L = (candidate[0].w + candidate[0].h)*0.5;
				unsigned int centre_x = candidate[0].x;
        for (int i = 0; i < candidate_count; i++) 
				{ 
/**/
						ips200_draw_line((candidate[i].x - candidate[i].w/2), (candidate[i].y - candidate[i].h/2), (candidate[i].x + candidate[i].w/2), (candidate[i].y - candidate[i].h/2), 0xffff);
            ips200_draw_line((candidate[i].x - candidate[i].w/2), (candidate[i].y - candidate[i].h/2), (candidate[i].x - candidate[i].w/2), (candidate[i].y + candidate[i].h/2), 0xffff);
            ips200_draw_line((candidate[i].x - candidate[i].w/2), (candidate[i].y + candidate[i].h/2), (candidate[i].x + candidate[i].w/2), (candidate[i].y + candidate[i].h/2), 0xffff);
            ips200_draw_line((candidate[i].x + candidate[i].w/2), (candidate[i].y - candidate[i].h/2), (candidate[i].x + candidate[i].w/2), (candidate[i].y + candidate[i].h/2), 0xffff);
						
//						draw_bigpoint(candidate[i].x, candidate[i].y, RGB565_WHITE);
						if (!corrode(candidate[i].x, candidate[i].y, condition, &candidate[i])) // 有效检测
						{
//								draw_bigpoint(candidate[i].x, candidate[i].y, RGB565_YELLOW);
								err_count++;
								continue;
						}
            unsigned int current_L = (candidate[i].w + candidate[i].h)*0.5;
						unsigned int current_x = candidate[i].x;
            // 若当前候选面积更大，更新最优索引
            if (current_L >= max_L*1.5) 
						{
								centre_x = current_x;
                max_L = current_L;
                best_idx = i;
            }
						// 面积接近的两个目标，选取更靠近屏幕中间的
						else if (abs(current_L-max_L)<0.5*MIN(current_L, max_L) && abs(current_x-160)<abs(centre_x-160))
						{
								centre_x = current_x;
                max_L = current_L;
                best_idx = i;
						}
        }
				if (err_count == candidate_count) return 0;	//全是无效目标 退出
//        x0 = candidate[best_idx].x;
//        y0 = candidate[best_idx].y;
        resu->x = candidate[best_idx].x;
        resu->y = candidate[best_idx].y;
        resu->w = candidate[best_idx].w;
        resu->h = candidate[best_idx].h;
//        area.x_start = result.x - ((result.w) >> 1);
//        area.x_end   = result.x + ((result.w) >> 1);
//        area.y_start = result.y - ((result.h) >> 1);
//        area.y_end   = result.y + ((result.h) >> 1);
        return 1;
    }

}