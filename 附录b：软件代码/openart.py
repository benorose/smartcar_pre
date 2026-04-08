import pyb
import sensor, image, time, math
import os, tf
from machine import UART

import seekfree, pyb
import gc
# 串口初始化 - 波特率115200
uart = UART(2, baudrate=115200)

# 摄像头初始化
sensor.reset()
sensor.set_pixformat(sensor.RGB565)
sensor.set_framesize(sensor.QVGA)
#sensor.set_brightness(375)
sensor.set_brightness(1200)
sensor.skip_frames(time = 20)
sensor.set_auto_gain(False)
sensor.set_auto_whitebal(True, (0, 0x80, 0))
clock = time.clock()

#Light=pyb.LED(4)
#Light.on()

#=================================================================
#=============================状态变量
#=================================================================
is_recognizing = 0  # 是否正在进行图像识别
pushing_flag=0      #是否检测箱子是否到达指定位置
confidence_threshold = 0.7  # 置信度阈值
binary_way=0 #使用二值化的方法
# 设置色块检测阈值，可以在工具的阈值编辑器调整阈值,阈值采用的LAB色彩阈值
red_thresholds = [(20, 60, 0, 100, 14, 50)]
blue_threshold = [(0, 61, -16, 60, -95, -8)]
thresholds = blue_threshold

#====================================加载各种模型====================================================
# 16分类模型（检测object和write）
sixteen_net_path = "16 7.tflite"
sixteen_labels = [line.rstrip() for line in open("/sd/sobject.txt")]
sixteen_net = tf.load(sixteen_net_path, load_to_fb=True)

# 加载数字目标检测模型
face_detect = '/sd/num jiance.tflite'
net_detect = tf.load(face_detect)

#加载物品目标检测模型
ob_face_detect = '/sd/wupin jiance.tflite'
#ob_face_detect = '/sd/gongju jiance3.tflite'
ob_net_detect = tf.load(ob_face_detect)


# 加载数字分类模型和标签
net_classify_path = "num6.tflite"
labels = [line.rstrip() for line in open("/sd/single num.txt")]
net_classify = tf.load(net_classify_path, load_to_fb=True)

# 加载数字0~99分类模型和标签
net_classify_path_100num = "100num.tflite"
labels_100num = [line.rstrip() for line in open("/sd/100num.txt")]
net_classify_100num = tf.load(net_classify_path, load_to_fb=True)

# 加载全向数字分类模型和标签
all_net_classify_path = "all.tflite"
all_labels = [line.rstrip() for line in open("/sd/all num.txt")]
all_net_classify = tf.load(all_net_classify_path, load_to_fb=True)
#========================================================================================


#=================================================================
#=============================通信
#=================================================================
# 发送固定响应帧 FF AA 01 81 80 7F 1F
def send_response_frame_01():
    frame = bytearray([0xFF, 0xAA, 0x01, 0x81, 0x80, 0x7F, 0x1F])
    uart.write(frame)

# 发送识别结果帧 FF AA 02 01 [结果] 7F 1F
def send_recognition_result(top_label):
    num = int(top_label, 16)
    # 根据num值选择不同的帧格式
    if num in [109, 110, 111, 112, 113, 114, 115]:  #电子外设
        frame = bytearray([0xFF, 0xAA, 0x02, 0x01, num, 0x7F, 0x1F])

    elif num in [101, 102, 103, 104, 105, 106, 107, 108]:   #常用工具
        frame = bytearray([0xFF, 0xAA, 0x02, 0x02, num, 0x7F, 0x1F])
    uart.write(frame)

# 发送write识别结果帧 FF AA 03 02 [数字] 7F 1F
def send_write_result(digit):
    digit1=int(digit)
    if digit1%2==1:
        frame = bytearray([0xFF, 0xAA, 0x03, 0x01, digit1, 0x7F, 0x1F])
        uart.write(frame)
    else:
        frame = bytearray([0xFF, 0xAA, 0x03, 0x02, digit1, 0x7F, 0x1F])
        uart.write(frame)

# 发送write识别结果帧 FF AA 03 02 01 7F 1F
def send_pushing_flag():
    frame = bytearray([0xFF, 0xAA, 0x04, 0x88, 0x01, 0x7F, 0x1F])
    uart.write(frame)

#============================================================

#将工具集的字符翻译为能看懂的字符
def code_change(code_in):
    if(code_in=="6e"):
        return "10_keyboard"
    if(code_in=="6f"):
        return "11_mobile_phone"
    if(code_in=="70"):
        return "12_mouse"
    if(code_in=="71"):
        return "13_headphones"
    if(code_in=="72"):
        return "14_monitor"
    if(code_in=="73"):
        return "15_speaker"
    if(code_in=="74"):
        return "16_num"
    if(code_in=="65"):
        return "1_wrench"
    if(code_in=="66"):
        return "2_soldering_iron"
    if(code_in=="67"):
        return "3_electrodrill"
    if(code_in=="68"):
        return "4_tape_measure"
    if(code_in=="69"):
        return "5_screwdriver"
    if(code_in=="6a"):
        return "6_pliers"
    if(code_in=="6b"):
        return "7_oscillograph"
    if(code_in=="6c"):
        return "8 multimeter"
    if(code_in=="6d"):
        return "9 printer"
    return code_in

#=============================数字识别部分（旋转识别，先框再转）==========================================
# 图片旋转 1 0度 2 90度 3 180 4 270
def rotate(num, img):
    if num == 0:
        # 0 degrees: no changes
        return img.replace(vflip=False, hmirror=False, transpose=False)
    elif num == 90:
        # 90° clockwise: transpose + horizontal flip
        return img.replace(vflip=True,  hmirror=False, transpose=True)
    elif num == 180:
        # 180°: vertical + horizontal flip
        return img.replace(vflip=True, hmirror=True, transpose=False)
    elif num == 270:
        # 270° clockwise: transpose + vertical flip
        return img.replace(vflip=False, hmirror=True,  transpose=True)
    else:
        raise ValueError("Invalid rotation number. Use 0, 90, 180, or 270.")

# 目标检测并在原图上绘制边界框
def object_detect_1(first_img):
    cot=0
    img_detect = first_img.copy(0.75, 1)  # 创建检测用的图像副本
    detections = tf.detect(ob_net_detect, img_detect)  # 执行目标检测

    # 寻找置信度最高的目标
    best_obj = None
    best_score = 0.70  # 初始化最佳分数为阈值

    for obj in detections:
        x1, y1, x2, y2, label, score = obj
        if score > best_score:  # 如果当前分数高于最佳分数
            best_score = score
            best_obj = obj
            cot=1

    cropped_img = first_img
    if best_obj is not None:  # 如果找到了符合条件的目标
        x1, y1, x2, y2, label, score = best_obj
        # 计算边界框尺寸
        w = x2 - x1
        h = y2 - y1
        # 转换为图像坐标
        x1 = int(x1 * first_img.width())
        y1 = int(y1 * first_img.height())
        w = int(w * first_img.width())
        h = int(h * first_img.height())

        if(w>=h):
            h=w
        else:
            w=h

        # 在原图上绘制边界框和标签
        #color = (255, 0, 0)  # 红色框
        #img.draw_rectangle(x1, y1, w, h, color=color, thickness=2)

        '''
        # 确保标签文本在图像范围内
        if y1 > 10:
            img.draw_string(x1, y1-10, f"{label}: {score:.2f}", color=color, scale=1)
        else:
            img.draw_string(x1, y1+h+2, f"{label}: {score:.2f}", color=color, scale=1)
        '''

        cropped_img = img.copy(roi=(x1,y1,w,h))

    return cropped_img , cot # 返回边界框内的图像


# 16分类
def classify_16(digit_img_scaled):
    for result in tf.classify(sixteen_net, digit_img_scaled, min_scale=1, scale_mul=0.9, x_overlap=0, y_overlap=0):
        sorted_list = sorted(zip(sixteen_labels, result.output()),key=lambda x: x[1], reverse=True)
        if sorted_list:
            top_label, top_confidence = sorted_list[0]
            return {
        'label': top_label,
        'confidence': top_confidence
        }


#目标检测并放入160x160白色背景，输出两者叠加的图片
def object_detect(first_img):
    img_list = []
    x_list = []
    y_list = []
    w_list = []
    h_list = []
    confidence_list = []  # 新增：存储置信度分数

    img_detect = first_img.copy(0.75, 1)
    for obj in tf.detect(net_detect, img_detect):
        x1, y1, x2, y2, label, scores = obj
        if scores > 0.70:  # 检测置信度阈值
            w = x2 - x1
            h = y2 - y1
            x1 = int(x1 * first_img.width())
            y1 = int(y1 * first_img.height())
            w = int(w * first_img.width())
            h = int(h * img.height())  # 注意：这里img变量未定义，可能是first_img的笔误

            # 提取检测到的数字区域
            digit_roi = (x1, y1, w, h)
            digit_img = first_img.copy(roi=digit_roi)

            # 调整图像大小
            if w >= 150 or h >= 150:
                digit_img = digit_img.copy(0.8, 0.8)
            elif w <= 50 and h <= 50:
                digit_img = digit_img.copy(3, 3)
            elif w <= 75 and h <= 75:
                digit_img = digit_img.copy(2, 2)
            elif w <= 100 and h <= 100:
                digit_img = digit_img.copy(1.5, 1.5)

            # 二值化处理
            if binary_way == 0:
                binary_img = digit_img
            elif binary_way == 1:
                black_threshold = (0, 60, -128, 127, -128, 0)  # HSV中的黑色区域
                binary_img = digit_img.binary([black_threshold], invert=True)
                binary_img.erode(2)  # 减少小噪点
                binary_img.dilate(2)  # 填充空洞
            elif binary_way == 2:
                binary_img = digit_img.binary([(60, 255)])  # 尝试二值化
                binary_img.erode(2)  # 减少小噪点
                binary_img.dilate(2)  # 填充空洞

            digit_img_1 = binary_img.copy(1, 1)

            # 图像预处理：居中到白色背景
            square_size = 160
            white_bg = image.Image(square_size, square_size, sensor.RGB565, color=(255, 255, 255))
            white_bg = white_bg.binary([(0, 255)])
            x = (square_size - digit_img_1.width()) // 2
            y = (square_size - digit_img_1.height()) // 2

            white_bg.draw_image(digit_img_1, x, y)

            # 保存结果和置信度
            img_list.append(white_bg)
            x_list.append(x1)
            y_list.append(y1)
            w_list.append(w)
            h_list.append(h)
            confidence_list.append(scores)  # 新增：保存当前检测的置信度

    # 仅保留置信度最高的两个结果
    if len(confidence_list) > 2:
        # 获取置信度排序后的索引
        sorted_indices = sorted(range(len(confidence_list)), key=lambda i: confidence_list[i], reverse=True)
        top_two_indices = sorted_indices[:2]

        # 筛选结果列表
        img_list = [img_list[i] for i in top_two_indices]
        x_list = [x_list[i] for i in top_two_indices]
        y_list = [y_list[i] for i in top_two_indices]
        w_list = [w_list[i] for i in top_two_indices]
        h_list = [h_list[i] for i in top_two_indices]

    return {
        'img_list': img_list,
        'x_list': x_list,
        'y_list': y_list,
        'w_list': w_list,
        'h_list': h_list
    }


#显示框选数字,列表进入
def show_object_result(img_in):
    for i in range(len(img_in)):
        if(i%2==0):
            img.draw_image(img_in[i],0,0)
        else:
            img.draw_image(img_in[i],160,0)

#单向数字识别部分
def num_classify(digit_img_scaled):
    # 数字分类
    for result in tf.classify(net_classify, digit_img_scaled, min_scale=1, scale_mul=0.9, x_overlap=0, y_overlap=0):
        sorted_list = sorted(zip(labels, result.output()),key=lambda x: x[1], reverse=True)
        if sorted_list:
            top_label, top_confidence = sorted_list[0]
            return{
                'label': top_label,
                'confidence': top_confidence,
                }

#0~99数字识别部分
def num_classify_100num(digit_img_scaled):
    # 数字分类
    for result in tf.classify(net_classify_100num, digit_img_scaled, min_scale=1, scale_mul=0.9, x_overlap=0, y_overlap=0):
        sorted_list = sorted(zip(labels_100num, result.output()),key=lambda x: x[1], reverse=True)
        if sorted_list:
            top_label, top_confidence = sorted_list[0]
            return{
                'result': top_label,
                'confidence': top_confidence,
                }


#全向数字识别部分
def all_num_classify(img_in):
    #print("开始分类...")
    try:
        # 添加调试输出
        #print("调用 tf.classify 前")
        results = list(tf.classify(all_net_classify, img_in, min_scale=1, scale_mul=0.9, x_overlap=0, y_overlap=0))
        #print(f"获取到 {len(results)} 个结果")

        for result in results:
            sorted_list = sorted(zip(all_labels, result.output()), key=lambda x: x[1], reverse=True)
            if sorted_list:
                top_label, top_confidence = sorted_list[0]
                return {
                    'label': top_label,
                    'confidence': top_confidence
                }
        #print("没有找到分类结果")
        return None
    except Exception as e:
        print(f"分类过程中发生错误: {e}")
        return None

def all_num(img):
    all_results = []
    best_result = []
    quanxiangresult = []
    #对数字进行目标检测
    object_result = object_detect(img)
    object_result_img=object_result['img_list']
    #show_object_result(object_result_img)

    x_err=0
    y_err=0
    if(len(object_result['x_list'])>=2):
        x_err=abs(abs(object_result['x_list'][0]+object_result['w_list'][0])-abs(object_result['x_list'][1]+object_result['w_list'][1]))
        y_err=abs(abs(object_result['y_list'][0]+object_result['h_list'][0])-abs(object_result['y_list'][1]+object_result['h_list'][1]))

    if(x_err > y_err+10):
        turning_angle=[0,180]#只旋转0°和180°（数字框为左右方向）
    elif(x_err < y_err-10):
        turning_angle=[90,270]#只旋转90°和270°（数字框为上下方向）
    else:
        turning_angle=[0,90,180,270]#不确定数字框的相对位置
    #=========================================全向识别部分========================================================
    #用全向识别，识别正确数字
    for i in range(len(object_result_img)):
        img_all=object_result_img[i].copy()
        all_results_all = []
        turning_angle_all=[0,90,180,270]
        for degree in turning_angle_all:
            result_out={}
            img_rotated=img_all.copy()
            rotate(degree,img_rotated)
            #print(type(img_rotated))
            #img.draw_image(img_rotated,0,0)
            result_out = all_num_classify(img_rotated)
            #print(result_out['label'])
            all_results_all.append({
                'result': result_out['label'],
                'confidence': result_out['confidence'],
                'angle': degree
            })
        # 统计每个结果出现的次数
        count_map = {}
        for item in all_results_all:
            res = item['result']
            if res in count_map:
                count_map[res] += 1
            else:
                count_map[res] = 1

        # 查找出现次数>=2的结果
        reliable_results = []
        for res, cnt in count_map.items():
            if cnt >= 2:
                reliable_results.append(res)

        if reliable_results:
            # 如果有多个可靠结果，选择置信度最高的
            max_confidence = -1
            best_result = None
            for res in reliable_results:
                # 计算该结果的总置信度
                total_confidence = sum(item['confidence'] for item in all_results_all if item['result'] == res)
                if total_confidence > max_confidence:
                    max_confidence = total_confidence
                    best_result = res
            #print(f"全向输出结果为{best_result}")
            quanxiangresult.append(best_result)
        else:
            # 没有可靠结果，返回置信度最高的
            quanxiangresult.append(max(all_results_all, key=lambda x: x['confidence'])['result'])
     #=================================================================================================
    print(quanxiangresult)

    #对数字进行旋转并识别
    for degree in turning_angle:
        #degree =270
        digits = []
        confidence_sum=0
        original_confidence_sum=0

        for i in range(len(object_result_img)):
            img_rotated=object_result_img[i].copy()
            rotate(degree,img_rotated)
            num_check_result = num_classify(img_rotated)

            #用全向识别结果来修正识别结果
            labal_1=num_check_result['label'][0]
            original_confidence=num_check_result['confidence']
            if(labal_1!=quanxiangresult[i]):
                num_check_result['confidence']=0

            digits.append({
                'label': labal_1,
                'label_all': quanxiangresult[i],
                'image': img_rotated,
                'confidence': num_check_result['confidence'],
                'original_confidence':original_confidence,
                'x':object_result['x_list'][i],
                'y':object_result['y_list'][i],
                'degree': degree
            })
            # 计算置信度总和
            confidence_sum=confidence_sum+num_check_result['confidence']
            original_confidence_sum=original_confidence_sum+original_confidence

        # 按x坐标排序并拼接结果
        result_str = ''

        #对结果进行排序
        if(degree==0):
            digits.sort(key=lambda d: d['x'])
            result_str = ''.join([d['label'] for d in digits])
        elif(degree==90):
            digits.sort(key=lambda d: d['y'],reverse=True)
            result_str = ''.join([d['label'] for d in digits])
        elif(degree==180):
            digits.sort(key=lambda d: d['x'],reverse=True)
            result_str = ''.join([d['label'] for d in digits])
        elif(degree==270):
            digits.sort(key=lambda d: d['y'])
            result_str = ''.join([d['label'] for d in digits])

        if(degree==0):
            digits.sort(key=lambda d: d['x'])
            result_str_all = ''.join([d['label_all'] for d in digits])
        elif(degree==90):
            digits.sort(key=lambda d: d['y'],reverse=True)
            result_str_all = ''.join([d['label_all'] for d in digits])
        elif(degree==180):
            digits.sort(key=lambda d: d['x'],reverse=True)
            result_str_all = ''.join([d['label_all'] for d in digits])
        elif(degree==270):
            digits.sort(key=lambda d: d['y'])
            result_str_all = ''.join([d['label_all'] for d in digits])

        #去掉第一个数字为0的情况
        if(result_str):
            if(result_str[0]=='0'):
                confidence_sum=0

        image_out=[]
        for i in digits:
            image_out.append(i['image'])

        # 打印当前方向的识别结果和置信度总和
        print(f"方向 {degree}°: 单向识别结果='{result_str}'，全向识别结果='{result_str_all}', 置信度总和={confidence_sum:.2f}")
        if(digits):
            all_results.append({
            'result': result_str_all,
            'image':image_out,
            'confidence_sum': confidence_sum,
            'original_confidence_sum':original_confidence_sum,
            'rotation_degree':degree
            })
        # 找出置信度总和最高的结果
    if(all_results):
        best_result = max(all_results, key=lambda r: r.get('confidence_sum', 0))
        if(best_result['confidence_sum']==0):
            best_result = max(all_results, key=lambda r: r.get('original_confidence_sum', 0))

        # 显示最佳结果
        print(f"\n最佳识别结果 (旋转{best_result['rotation_degree']}°): {best_result['result']}")
        print(f"置信度总和: {best_result.get('confidence_sum', 0):.2f}")

    if(len(object_result_img)):
        average_confidence=best_result.get('confidence_sum')/len(object_result_img)

    #if(best_result):
        #show_object_result(best_result['image'])

    print("-" * 50)  # 分隔线，提高可读性
    if(best_result['result'] and average_confidence):
        return best_result['result'],average_confidence
    else:
        return "err",0
#=================================================================================

# 主循环=================================================================
while(True):
    try:
        clock.tick()
        result=0
        num_confidence=0
        img = sensor.snapshot()  # 捕获图像

        #============================================================
        #=======================检查串口输入
        #============================================================
        try:
            if uart.any():
                command = uart.read(1)  # 读取一个字节

                if command == b'\x01':  # 接收到01
                    send_response_frame_01()
                    print("收到命令01，已发送响应帧")

                elif command == b'\x02':  # 接收到02 - 开始识别
                    is_recognizing = True
                    print("收到命令02，开始图像识别")

                elif command == b'\x5A':  # 接收到5A - 停止识别
                    is_recognizing = False
                    pushing_flag = False
                    print("收到命令5A，停止图像识别")

                elif command == b'\x03':  # 接收到03 - 开始推箱
                    pushing_flag = True
                    print("收到命令  ，进行推箱出界识别")

        except Exception as e:
            print(f"通信输入失败 {e}")


        # 如果处于识别状态，则进行图像识别
        if is_recognizing:


            try:
                top_label=None
                lowlight_img=img.copy()
                lowlight_img.gamma_corr(gamma=0.8, contrast=1.0, brightness=0.0)
                #img.draw_image(lowlight_img,0,0)

                processed_img , object_detect_check = object_detect_1(lowlight_img)  # 执行目标检测并绘制边界框
                #classify_result=classify(processed_img)
                if(object_detect_check):
                    object_result_img=processed_img.copy()
                else:
                    object_result_img=img.copy()
                    print("empty")



                #=========================================全向识别部分========================================================
                # 用全向识别，识别16分类

                if object_result_img:
                    img_all = object_result_img.copy()
                    all_results_all = []
                    turning_angles = [0, 90, 180, 270]
                    best_result = None
                    best_avg_confidence = 0.0
                    cont=0
                    last_result_cot=0
                    # 第一步：对四个角度进行分类
                    for degree in turning_angles:
                        img_rotated = img_all.copy()
                        rotate(degree, img_rotated)
                        result_out = classify_16(img_rotated)
                        print(f"角度 {degree} 的分类结果: {code_change(result_out['label'])}")
                        result_cot=result_out['label']
                        if(last_result_cot==result_cot):
                            cont=cont+1
                        last_result_cot=result_cot
                        current_result = {
                            'result': result_out['label'],
                            'confidence': result_out['confidence'],
                            'angle': degree
                        }
                        all_results_all.append(current_result)
                        if(cont>=2):
                            break

                    # 第二步：统计每个结果的出现次数
                    result_counts = {}
                    for item in all_results_all:
                        result_counts[item['result']] = result_counts.get(item['result'], 0) + 1

                    # 第三步：确定最佳结果
                    # 策略1：查找出现次数>=3的结果
                    for res, cnt in result_counts.items():
                        if cnt >= 3:
                            # 计算平均置信度
                            total_confidence = sum(item['confidence'] for item in all_results_all if item['result'] == res)
                            best_avg_confidence = total_confidence / cnt
                            best_result = res
                            break

                    # 策略2：查找出现次数>=2的结果，并选择累加置信度最高的，同时计算其平均置信度
                    if not best_result:
                        reliable_results = [res for res, cnt in result_counts.items() if cnt >= 2]
                        if reliable_results:
                            # 选择累加置信度最高的结果
                            best_result = max(reliable_results,
                                             key=lambda res: sum(item['confidence']
                                                               for item in all_results_all
                                                               if item['result'] == res))

                            # 计算该结果的平均置信度
                            cnt = result_counts[best_result]
                            total_confidence = sum(item['confidence'] for item in all_results_all if item['result'] == best_result)
                            best_avg_confidence = total_confidence / cnt

                            print(f"累加了 {cnt} 次置信度来确定最佳结果")

                    # 策略3：返回置信度最高的结果（只有1次）
                    if not best_result:
                        best_result_obj = max(all_results_all, key=lambda x: x['confidence'])
                        best_result = best_result_obj['result']
                        best_avg_confidence = best_result_obj['confidence']  # 只有一次，平均置信度等于本身

                    # 输出最终结果和平均置信度
                    print(f"全向输出结果为{code_change(best_result)}，平均置信度: {best_avg_confidence:.4f}")

                    top_label = best_result
                    top_confidence = best_avg_confidence
                    result_confidence = top_confidence
                #=======

                try:
                    if top_label == "74" and top_confidence >= confidence_threshold:
                        if(0):
                    #==================================100分类======================================
                            result_100num=num_classify_100num(img)
                            result=result_100num['result']
                            num_confidence=result_100num['confidence']
                    #==================================
                        else:
                    #==================================单个数字分类======================================
                            result,num_confidence=all_num(img)
                    #==================================

                        if result!="err" and num_confidence>=confidence_threshold:
                            send_write_result(result)
                            print(f"《《《《《《《《《《识别结果为数字: {result}，置信度为({num_confidence:.2%})》》》》》》》》》》")
                        elif result=="err":
                            print(f"《《《《《《《《《《识别结果为数字，数字识别置信度低于阈值:（{num_confidence}.2%）》》》》》》》》》》")

                    elif top_label != "74" and top_confidence >= confidence_threshold:
                        result=top_label
                        send_recognition_result(result)
                        resulttrans=code_change(result)
                        print(f"《《《《《《《《《《识别结果为工具: {resulttrans},({result_confidence:.2%})》》》》》》》》》》")

                    else:
                        resulttrans=code_change(result)
                        print(f"《《《《《《《《《《结果置信度不足: {resulttrans},{result_confidence:.2%}》》》》》》》》》》")
                except Exception as e:
                    print(f"《《《《《《《《《《识别失败2 {e}》》》》》》》》》》")
            except Exception as e:
                print(f"《《《《《《《《《《识别失败1 {e}》》》》》》》》》》")


        #============================================================
        #=======================如果处于识别状态，则进行图像识别
        #============================================================
        if pushing_flag:
            pushingover=0
            push_image = img.copy()
            push_image.median(3)#中值模糊

            try:
                biggest_pixels = 0
                biggest_blob = 0
                # 根据阈值检测色块
                # thresholds 色彩阈值
                # pixels_threshold像素阈值 小于此值会过滤掉
                # area_threshold面积阈值 色块外接矩形的面积小于此值会被过滤
                # merge 将同一位置的阈值合并
                for blob in push_image.find_blobs(thresholds, pixels_threshold=6000, area_threshold=8000, merge=True):
                    img.draw_rectangle(blob.rect())
                    print(type(blob))
                    #blob:{"x":0, "y":0, "w":292, "h":58, "pixels":6380, "cx":115, "cy":15, "rotation":3.076045, "code":1, "count":1, "perimeter":1284, "roundness":0.023011}
                    if(biggest_pixels<=blob[4]):
                        biggest_blob=blob
                        biggest_pixels=blob[4]

                print(biggest_blob)

                color = (0, 255, 0)
                img.draw_rectangle(biggest_blob[5], biggest_blob[6], 3, 3, color=color, thickness=3)

                #img.draw_image(push_image,0,0)


                if(biggest_blob[4]>=35000):#计算蓝色像素格数量判断箱子是否出界
                    pushingover=1
                    #pushing_flag=0
                    send_pushing_flag()

            except Exception as e:
                    print(f"《《《《《《《《《《未检测到推箱子终点 {e}》》》》》》》》》》")

        print(f"FPS: {clock.fps()}")
        print("=" * 50)  # 分隔线，提高可读性
        gc.collect()
    except Exception as e:
        print(f"运行失败{e}")



