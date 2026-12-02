
#ifndef _MOCK_KERNEL_H
#define _MOCK_KERNEL_H
#include <stddef.h>
#include <stdarg.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long u64;
typedef int s32;
typedef _Bool bool;
#define true 1
#define false 0
#ifndef NULL
#define NULL ((void *)0)
#endif
typedef long ssize_t;

#define GFP_KERNEL 0
#define GPIOD_OUT_HIGH 0
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define IS_ERR(p) 0
#define PTR_ERR(p) 0
#define ERR_PTR(e) ((void *)(long)(e))
#define EXPORT_SYMBOL(x)
#define EXPORT_SYMBOL_GPL(x)
#define MODULE_DEVICE_TABLE(t, n)
#define MODULE_AUTHOR(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_LICENSE(x)
#define __init
#define __exit

struct device_node;
struct fwnode_handle;
struct attribute { const char *name; unsigned short mode; };
struct attribute_group { const struct attribute *const *attrs; };

struct device {
	void *driver_data;
	struct device_node *of_node;
	struct fwnode_handle *fwnode;
};

struct fwnode_handle *dev_fwnode(const struct device *dev);
void *dev_get_drvdata(const struct device *dev);
void dev_set_drvdata(struct device *dev, void *data);
int dev_err_probe(const struct device *dev, int err, const char *fmt, ...);
void dev_info(const struct device *dev, const char *fmt, ...);
void dev_dbg(const struct device *dev, const char *fmt, ...);
void *devm_kzalloc(struct device *dev, size_t size, int flags);

struct gpio_desc;
struct gpio_desc *devm_gpiod_get_optional(struct device *dev, const char *con_id, int flags);
void gpiod_set_value_cansleep(struct gpio_desc *desc, int value);

struct i2c_client { struct device dev; unsigned short addr; };
struct i2c_device_id { char name[20]; unsigned long driver_data; };
struct of_device_id { char compatible[64]; const void *data; };
struct device_driver { const char *name; const struct of_device_id *of_match_table; };
struct i2c_driver {
	struct device_driver driver;
	int (*probe)(struct i2c_client *client);
	void (*remove)(struct i2c_client *client);
	const struct i2c_device_id *id_table;
};
void i2c_set_clientdata(struct i2c_client *client, void *data);
s32 i2c_smbus_write_byte_data(const struct i2c_client *client, u8 command, u8 value);
s32 i2c_smbus_read_byte_data(const struct i2c_client *client, u8 command);
int i2c_add_driver(struct i2c_driver *drv);
void i2c_del_driver(struct i2c_driver *drv);
#define module_i2c_driver(drv) \
	static int __init m_init(void) { return i2c_add_driver(&drv); } \
	static void __exit m_exit(void) { i2c_del_driver(&drv); }

enum led_brightness { LED_OFF = 0, LED_ON = 1 };
struct led_classdev {
	const char *name;
	int max_brightness;
	enum led_brightness brightness;
	int (*brightness_set_blocking)(struct led_classdev *led_cdev, enum led_brightness value);
	const struct attribute_group **groups;
	struct device *dev;
	void *priv;
};
struct led_init_data {
	struct fwnode_handle *fwnode;
	const char *devicename;
	const char *default_label;
	const char *devicename_override;
};
int devm_led_classdev_register_ext(struct device *parent, struct led_classdev *led_cdev,
				   struct led_init_data *init_data);

struct mutex { int dummy; };
void mutex_init(struct mutex *lock);
void mutex_lock(struct mutex *lock);
void mutex_unlock(struct mutex *lock);

void msleep(unsigned int msecs);
void usleep_range(unsigned long min, unsigned long max);
int sysfs_emit(char *buf, const char *fmt, ...);
int sscanf(const char *buf, const char *fmt, ...);
int kstrtouint(const char *s, unsigned int base, unsigned int *res);

#define DEVICE_ATTR_RW(_name) \
	struct device_attribute dev_attr_##_name = { { #_name, 0644 } }
#define DEVICE_ATTR_WO(_name) \
	struct device_attribute dev_attr_##_name = { { #_name, 0200 } }
struct device_attribute { struct attribute attr; };
#define ATTRIBUTE_GROUPS(_name) \
	static const struct attribute_group _name##_group = { .attrs = _name##_attrs }; \
	static const struct attribute_group *_name##_groups[] = { &_name##_group, NULL }
#endif

#ifndef _MOCK_EXTRA
#define _MOCK_EXTRA
/* ---- 扩展：leds-aw22xxx / ktz8869 需要 ---- */
struct firmware { unsigned int size; const unsigned char *data; };
int request_firmware(const struct firmware **fw, const char *name, struct device *dev);
void release_firmware(const struct firmware *fw);
int strcmp(const char *a, const char *b);
int snprintf(char *buf, unsigned long size, const char *fmt, ...);

struct regmap;
struct regmap_config {
	int reg_bits;
	int val_bits;
	unsigned int max_register;
};
struct regmap *devm_regmap_init_i2c(struct i2c_client *client, const struct regmap_config *cfg);
int regmap_write(struct regmap *m, unsigned int reg, unsigned int val);
int regmap_read(struct regmap *m, unsigned int reg, unsigned int *val);
int regmap_update_bits(struct regmap *m, unsigned int reg, unsigned int mask, unsigned int val);

struct backlight_device;
struct backlight_properties {
	int type;
	int max_brightness;
	int brightness;
	int scale;
};
struct backlight_ops {
	unsigned int options;
	int (*update_status)(struct backlight_device *);
};
#define BL_CORE_SUSPENDRESUME 1
#define BACKLIGHT_RAW 0
#define BACKLIGHT_SCALE_LINEAR 0
int backlight_get_brightness(struct backlight_device *bd);
void *bl_get_data(struct backlight_device *bd);
int backlight_update_status(struct backlight_device *bd);
struct backlight_device *devm_backlight_device_register(struct device *dev, const char *name,
	struct device *parent, void *data, const struct backlight_ops *ops,
	struct backlight_properties *props);

#define min_t(type, a, b) ((type)(a) < (type)(b) ? (type)(a) : (type)(b))
static inline int ilog2(unsigned long n) { int r = 0; while (n >>= 1) r++; return r; }
#endif

#ifndef _MOCK_ERRNO
#define _MOCK_ERRNO
#define EINVAL 22
#define ENOMEM 12
#define ENODEV 19
#define ENOENT 2
#define EIO 5
#define EOPNOTSUPP 95
#define EBUSY 16
void dev_warn(const struct device *dev, const char *fmt, ...);
void dev_err(const struct device *dev, const char *fmt, ...);
#endif

#ifndef _MOCK_EXTRA2
#define _MOCK_EXTRA2
#define BIT(n) (1UL << (n))
int of_property_read_u32(const struct device_node *np, const char *propname, u32 *out);
bool of_property_read_bool(const struct device_node *np, const char *propname);
void *i2c_get_clientdata(const struct i2c_client *client);
void *memset(void *s, int c, unsigned long n);
struct backlight_device { struct backlight_properties props; void *data; };
#endif
