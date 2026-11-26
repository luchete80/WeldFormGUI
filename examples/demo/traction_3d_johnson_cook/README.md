# Tracción 3D con daño Johnson–Cook

Abrí `demo.wfmodel` en WeldFormGUI. En el paso implícito, el diálogo
**Johnson-Cook Damage…** muestra el daño habilitado. Usá el ejecutable
`weldform_imp_3d` compilado con soporte de erosión. También podés ejecutar
`weldform_imp_3d demo.wfinput` desde esta carpeta.

La malla, el material de flujo y las condiciones de tracción provienen del
ejemplo `traction_3d`. El remallado está apagado. Para que el borrado se vea
en una corrida corta se configuró una deformación de fractura constante
`D1 = 0.004`, con `D2–D5 = 0`. Este valor es para demostración y no
corresponde a una calibración del material.

La corrida dura 0.000225 s. Al final del paso 9, el log reporta 27
tetraedros borrados. El primer VTK tiene 2624 celdas y el final tiene 2597.
El ejemplo termina durante la erosión inicial, con el cuerpo aún conectado.
