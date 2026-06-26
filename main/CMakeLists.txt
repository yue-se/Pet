idf_component_register( SRCS 

                            "main.c" 
                            "BSP/ir_sensor.c"
                            "BSP/pump.c"
                            "BSP/camera_driver.c"
                            "BSP/dht11.c"
                            "BSP/hx711.c"
                            "BSP/servo.c"
                            "IOT/wifi_connect.c"
                            "IOT/onenet_mqtt.c"
                            "IOT/onenet_token.c"
                            "IOT/onenet_dm.c"
                            "IOT/mqtt_protocol.c"
                            "IOT/websocket_video.c"

                        

                        INCLUDE_DIRS 
                            "."
                            "BSP"
                            "IOT"

                        REQUIRES 
                            cjson
                            esp_wifi 
                            nvs_flash 
                            esp_netif 
                            esp_event 
                            esp_http_server 
                            driver
                            esp32-camera
                            mbedtls
                            mqtt
                            esp-tls
                            tcp_transport
                            esp_http_client
                            esp_websocket_client

        
                        )
